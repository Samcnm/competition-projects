#ifndef HAL_BSP_K230D_UART_H
#define HAL_BSP_K230D_UART_H

#include <stdint.h>

/*
 * K230D(摄像头,裂缝宽度测量) -> WS63 节点2 的串口链路。
 *
 * 为什么单开一条 UART：裂缝宽度由 K230D 用摄像头 + 灰度剖面 FWHM 测出来，
 * WS63 侧没有算力也没有摄像头，只能当"转发 + 阈值判定 + 上云"的角色。
 * 两个芯片之间用 UART 最省事：K230D 的 MicroPython 有 machine.UART，
 * WS63 的 SDK 有 uapi_uart_*，两边都不需要额外的电平/协议芯片。
 *
 * 引脚（2026-11-05 按 SDK 源码 + EXB 板原理图定，不是猜的）：
 *   WS63  UART2  TX = GPIO_7   RX = GPIO_8   （uart_porting.c:156-157 写死的 SEL 寄存器）
 *   EXB   GPIO_7 -> 端口A 第 9 针(IO7)，要把 J7 跳线帽从 2-3 改到 1-2
 *         GPIO_8 -> 端口A 第 10 针(IO8)，直通不用跳线
 *         GND    -> J3 第 10 针
 *   K230D UART1  TX = GPIO40   RX = GPIO41    （ATk-DNK230D开发板IO引脚分配表.xlsx）
 *
 * !! K230D 侧物理座子（2026-11-05 补，之前只写了 GPIO 号没法接线）!!
 *   板上只有一个 PH 连接器：PH_1x04_P2.00mm（2.0mm 间距、4 针、水平）。
 *   GPIO40/41/44/45 四个信号从它出来——正点原子自己的"实验8 UART实验"
 *   用的就是 UART1=GPIO40/41 和 UART2=GPIO44/45，四个脚正好对上。
 *   UART0(GPIO38/39) 和 UART4(GPIO48/49) 焊死在板载 CH342K 上，未引出，用不了。
 *   两个坑：① 2.0mm 间距，普通 2.54 杜邦线插不进，要 PH2.0 4P 端子线或直接焊；
 *           ② 4 根针里没有 GND，共地得从板上 2.54 排针的 GND 脚另引。
 *   针序在任何文件里都查不到（原理图 PDF 字体是子集化编码提不出文字），
 *   上板前用 crack_yolo/k230_pinprobe.py 量，别猜。
 *
 * 为什么不用 UART0/UART1：
 *   UART0 = GPIO_17/18，走板载 CH340N，是日志口，占了。
 *   UART1 = GPIO_15/16，和 I2C1(SDA/SCL) 同一对焊盘，节点2 的 VL53L1X + OLED
 *          全挂 I2C1，不可能让出来。
 *   WS63 的 uart_bus_t 只有 0/1/2（platform_core.h: UART_BUS_MAX_NUMBER 3），
 *   UART2 是唯一空着的。
 */

/* 波特率。两边写死同一个值，K230D 侧 k230_link.py 必须一致 */
#define K230D_UART_BAUDRATE   115200

/* 帧格式，双向同构：
 *   5A A5 LEN TYPE PAYLOAD[LEN] CRC8
 * CRC8 覆盖 TYPE..PAYLOAD，多项式 0x07、初值 0x00（CRC-8/SMBUS）。
 * 选二进制不选 ASCII 行：串口线上有 VL53L1X 的 I2C 噪声和上电抖动，
 * 定长帧 + 校验能把丢字节和错字节分开，行协议分不开。
 */
#define K230D_FRAME_SOF0      0x5A
#define K230D_FRAME_SOF1      0xA5

#define K230D_TYPE_CRACK      0x01   /* K230D -> 节点：裂缝宽度 */
#define K230D_TYPE_ACK        0x81   /* 节点 -> K230D：收到一帧，回执 */

/* CRACK 帧载荷：uint16 小端宽度(0.01mm) + uint8 有效位 */
#define K230D_CRACK_PAYLOAD_LEN  3

/* 链路判活的窗口。K230D 每 200ms 发一帧，2s 收不到就当链路断了 */
#define K230D_LINK_TIMEOUT_MS  2000

/*
 * 初始化 UART2 并注册接收中断回调。在 bhm_sensors_init() 里调用一次。
 * 引脚复用由 uapi_uart_init -> uart_claim_pins -> uart_port_config_pinmux
 * 自动写 SEL 寄存器完成，这里再显式 set_mode 一遍只是双保险。
 */
void k230d_uart_init(void);

/*
 * 从接收环里把帧解析出来，更新最新读数，并回一个 ACK。
 * 必须放在主循环里周期调用（节点主循环 200ms 一拍，够了）：
 * 中断回调只做"字节搬进环"，解析和 uapi_uart_write 都不能在中断里做。
 */
void k230d_uart_poll(void);

/*
 * 取最新裂缝宽度。返回 0 表示链路是活的且读数有效，
 * 此时 *centi 是 0.01mm 为单位的宽度；返回非 0 表示没有可用读数
 * （K230D 没接、掉电、或者这一帧自带 valid=0）。
 */
int k230d_uart_get_crack(uint16_t *centi);

/* 链路是否活着（K230D_LINK_TIMEOUT_MS 内收到过帧）。OLED 和日志用 */
int k230d_uart_link_ok(void);

/* 累计收到的帧数 / CRC 错的帧数。诊断用，接错线时一眼看出是"没数据"还是"数据错" */
uint32_t k230d_uart_rx_frames(void);
uint32_t k230d_uart_rx_bad(void);

/*
 * 收到的原始字节总数，不管成不成帧。这是区分两类故障的唯一可靠依据：
 *   bytes 一直 0            -> 线上真的没有电平（接线、引脚、对方没发）
 *   bytes 在涨、frames 不涨 -> 有数据但解析不出来（波特率、TX/RX 接反、格式不对）
 * 只靠 rx/bad 分辨不出来：波特率错时收到的是乱码，可能永远凑不出帧头 5A A5，
 * 于是 rx 和 bad 都停在 0，和"一个字节都没来"长得一模一样。
 */
uint32_t k230d_uart_rx_bytes(void);

#endif
