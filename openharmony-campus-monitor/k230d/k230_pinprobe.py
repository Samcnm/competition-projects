# K230D -> WS63 节点2 接线前的针脚确认。
#
# 为什么需要这个脚本：ATk-DNK230D开发板IO引脚分配表.xlsx 只说 GPIO40/41/44/45
# "通过PH连接器引出"，没写 PH 座子里 4 根针谁是谁；板厂封装库里这个座子只有
# 一个型号 PH_1x04_P2.00mm，也没有针序。原理图 PDF 的字体是子集化编码，
# 文字提不出来。所以针序只能上板量——这个脚本就是干这个的，2 分钟出结果，
# 不猜。
#
# 用法：
#   1. K230D 用 CanMV 打开本文件，运行。
#   2. 万用表拨直流电压档，黑表笔接板上 GND（排针上丝印 GND 的那脚，
#      拿蜂鸣档对 USB 座金属外壳确认响即可），红表笔戳 PH 座子露出的金属针。
#   3. 屏幕每 3 秒换一个脚报名字，哪根针量到 3.3V 就是当前报的那个。
#   4. 把结果填到本文件末尾的 TABLE 里，之后照表接线。
#
# 跑完它会停在最后一行，不会退出，拔 USB 结束。

from machine import Pin, FPIOA
import time

# 这 4 个脚就是 PH 1x04 上的 4 个信号（依据板厂 IO 分配表 + 99SE 封装库）
CANDIDATES = [
    (40, "GPIO40 = UART1_TXD"),
    (41, "GPIO41 = UART1_RXD"),
    (44, "GPIO44 = UART2_TXD"),
    (45, "GPIO45 = UART2_RXD"),
]

HOLD_MS = 3000

fpioa = FPIOA()


def set_gpio(pin):
    # 不同 CanMV 版本的常量名不一样，取不到就退回用 IO 号本身。
    fn = getattr(FPIOA, "GPIO%d" % pin, None)
    if fn is None:
        fn = pin
    fpioa.set_function(pin, fn)


def all_inputs():
    # 全部拉成输入、不开上下拉。不开拉很重要：悬空的脚量到 0V 才认得出，
    # 开了上拉四根全是 3.3V，就分不出来了。
    for pin, _ in CANDIDATES:
        set_gpio(pin)
        try:
            Pin(pin, Pin.IN, pull=None)
        except TypeError:
            Pin(pin, Pin.IN)


def main():
    print("=" * 52)
    print("K230D PH 1x04 针脚确认")
    print("黑表笔接 GND，红表笔戳 PH 座的金属针")
    print("量到 3.3V 的那根 = 屏幕上当前报的名字")
    print("=" * 52)

    while True:
        for pin, name in CANDIDATES:
            all_inputs()
            set_gpio(pin)
            p = Pin(pin, Pin.OUT)
            p.value(1)
            print(">>> 当前高电平: %s   （%d ms）" % (name, HOLD_MS))
            t0 = time.ticks_ms()
            while time.ticks_diff(time.ticks_ms(), t0) < HOLD_MS:
                time.sleep_ms(50)
            p.value(0)
            all_inputs()
            print("    --- 全部变低，下一个 ---")
            time.sleep_ms(300)


main()

# ------------------------------------------------------------------
# 量完之后把结果填在这里，然后照这张表接线：
#
# TABLE = {
#     1: "",   # PH 座第 1 针量到高电平时屏幕上报的名字
#     2: "",
#     3: "",
#     4: "",
# }
#
# 接线（TX/RX 交叉，共地必须接）：
#   K230D UART1_TXD 所在针 --> WS63 GPIO_8  (UART2_RX, EXB 端口A 第10针)
#   K230D UART1_RXD 所在针 <-- WS63 GPIO_7  (UART2_TX, EXB 端口A 第9针)
#   K230D GND               --- WS63 GND    (EXB J3 第10针)
#
# WS63 侧还有一步不能漏：EXB J7 跳线帽从 2-3 挪到 1-2，
# 否则端口A 第9针(IO7) 不通，一个字节都收不到。
# ------------------------------------------------------------------
