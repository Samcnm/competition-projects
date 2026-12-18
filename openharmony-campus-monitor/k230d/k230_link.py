# K230D -> WS63 节点2 串口链路。
#
# 帧格式（与 WS63 侧 hal_bsp_k230d_uart.h 逐字节一致，改一边必须改两边）：
#     5A A5 LEN TYPE PAYLOAD[LEN] CRC8
# CRC-8/SMBUS：多项式 0x07、初值 0x00、不反转、不异或输出，
# 覆盖区间是 TYPE..PAYLOAD[LEN-1]（不含帧头、不含 LEN、不含 CRC 自身）。
#
# CRACK 帧（K230D -> 节点，唯一一种上行帧）：
#     LEN=3  TYPE=0x01  载荷 = uint16 小端裂缝宽度(0.01mm) + uint8 有效位
#     整帧 8 字节：5A A5 03 01 <lo> <hi> <valid> <crc>
#     LEN 只数载荷、不含 TYPE——两边都必须按这个来，见 _build_crack 的说明。
#     valid=1 表示这一帧真的测出了裂缝；0 表示没检出/测宽失败，
#     节点看到 0 就不置 BHM_FLAG_CRACK_VALID，网关侧裂缝通道整体不判超阈。
# ACK 帧（节点 -> K230D）：
#     LEN=0  TYPE=0x81  载荷空，整帧 5 字节：5A A5 00 81 <crc>
#     节点每收到一帧回一个。K230D 靠它判断节点在不在线——收不到 ACK
#     就在屏幕上显示"节点断开"，排线时不用猜是哪边没通。
#
# 为什么 5Hz：裂缝是慢变量，节点 1s 读一次最新值、2s 上云一次，
# 发再快平台也看不出差别，白占 CPU。5Hz 是"画面变化能跟上"和
# "不把 YOLO 推理拖慢"之间的折中。
#
# 引脚（DNK230D，依据 ATk-DNK230D开发板IO引脚分配表.xlsx 与板厂封装库）：
#     GPIO40 = UART1_TXD -> WS63 GPIO_8（UART2_RX，EXB 端口A 第10针）
#     GPIO41 = UART1_RXD <- WS63 GPIO_7（UART2_TX，EXB 端口A 第9针）
#     GND              --- WS63 GND（EXB J3 第10针）
# 注意 TX/RX 是交叉的：K230D 的发接 WS63 的收。
#
# !! 物理座子：板上只有一个 PH 连接器（PH_1x04_P2.00mm，2.0mm 间距，4 针）!!
#    GPIO40/41/44/45 四个信号就是从它出来的（正点原子自己的"实验8 UART实验"
#    用的就是 UART1=GPIO40/41 和 UART2=GPIO44/45，对得上）。
#    它不是 2.54 排针，普通杜邦线插不进，需要 PH2.0 4P 端子线或直接焊线。
#    **4 根针里没有 GND**，共地要另外从板上的排针/测试点引。
#    针脚顺序文件里查不到，上板前先用 k230_pinprobe.py 量出来，别猜。

SOF0 = 0x5A
SOF1 = 0xA5

TYPE_CRACK = 0x01
TYPE_ACK = 0x81

SEND_PERIOD_MS = 200     # 5Hz
ACK_TIMEOUT_MS = 3000    # 3s 没收到 ACK 就当链路断了

_uart = None
_last_send_ms = 0
_last_ack_ms = 0
_ack_cnt = 0
_tx_cnt = 0
_err_cnt = 0


def _crc8(data):
    # 逐位算，不建表。K230D 上一次只发 8 字节，建表省下的时间还不够建表本身。
    crc = 0x00
    for b in data:
        crc ^= b
        for _ in range(8):
            if crc & 0x80:
                crc = ((crc << 1) ^ 0x07) & 0xFF
            else:
                crc = (crc << 1) & 0xFF
    return crc


def init():
    # 延迟 import：这个模块会被 crack_demo 引，而 crack_demo 的启动顺序里
    # machine 还没就绪时会 ImportError。放到函数里，init() 由 main() 显式调。
    global _uart, _last_ack_ms
    from machine import UART, FPIOA
    import time

    # FPIOA 必须显式设。K230D 上电默认这些脚是普通 GPIO，
    # 不切功能的话 UART 照样能构造出来，但线上一个字节都不过去——
    # 失败时没有任何报错，只能靠示波器/逻辑分析仪看出来。
    fpioa = FPIOA()
    fpioa.set_function(40, FPIOA.UART1_TXD)
    fpioa.set_function(41, FPIOA.UART1_RXD)

    _uart = UART(UART.UART1, baudrate=115200, bits=UART.EIGHTBITS,
                 parity=UART.PARITY_NONE, stop=UART.STOPBITS_ONE)
    _last_ack_ms = time.ticks_ms()
    print("[link] uart1 init ok, 115200 8N1, tx=40 rx=41")


def _build_crack(centi, valid):
    # LEN 只数载荷，不含 TYPE。WS63 侧的状态机是"LEN 之后再收 LEN+1 个字节"
    # （TYPE 和载荷放在同一块里收，这样 CRC 覆盖的区间才是连续的），
    # 所以这里 LEN 写 3 而不是 4——写 4 节点会多吞一个字节，把 CRC 当成载荷，
    # 然后卡在等 CRC 的状态里，整条链路一个帧都过不去。
    payload = bytes([centi & 0xFF, (centi >> 8) & 0xFF,
                     1 if valid else 0])
    body = bytes([TYPE_CRACK]) + payload      # CRC 覆盖 TYPE..PAYLOAD
    return bytes([SOF0, SOF1, len(payload)]) + body + bytes([_crc8(body)])


def send_crack(centi, valid):
    # 发一帧裂缝宽度。调用方每帧都可以调，内部按 SEND_PERIOD_MS 节流——
    # 节流放这里而不是放调用方，调用方就少一个需要记住的约定。
    global _last_send_ms, _tx_cnt, _err_cnt
    if _uart is None:
        return False
    import time
    now = time.ticks_ms()
    if time.ticks_diff(now, _last_send_ms) < SEND_PERIOD_MS:
        return False
    _last_send_ms = now
    try:
        n = _uart.write(_build_crack(centi, valid))
    except Exception as e:
        _err_cnt += 1
        print("[link] write fail:", e)
        return False
    _tx_cnt += 1
    return True


def poll_ack():
    # 收节点的回执。必须每帧调：不回执节点就不知道 K230D 活着，
    # 而 UART 接收 FIFO 很小，不读会满，满了之后节点发过来的字节直接丢。
    global _last_ack_ms, _ack_cnt
    if _uart is None:
        return
    import time
    n = _uart.any()
    if not n:
        return
    data = _uart.read(n)
    if not data:
        return
    # 帧只有 5 字节，一次 read 拿到好几帧也正常（5Hz 发、推理每帧几十 ms）。
    # 不严格按帧边界切，只数"里面有几个 5A A5 00 81"——
    # 回执是定长定内容的，认出来就够了，不需要完整解析器。
    i = 0
    while i + 4 <= len(data):
        if (data[i] == SOF0 and data[i + 1] == SOF1
                and data[i + 2] == 0x00 and data[i + 3] == TYPE_ACK):
            _ack_cnt += 1
            _last_ack_ms = time.ticks_ms()
            i += 5
        else:
            i += 1


def link_ok():
    # 3s 内收到过 ACK 才算链路活着。只看"有没有收到字节"不够——
    # 线上有噪声字节时一样会有 any()，但那些不是回执。
    if _uart is None:
        return False
    import time
    return time.ticks_diff(time.ticks_ms(), _last_ack_ms) < ACK_TIMEOUT_MS


def stat():
    return (_tx_cnt, _ack_cnt, _err_cnt)
