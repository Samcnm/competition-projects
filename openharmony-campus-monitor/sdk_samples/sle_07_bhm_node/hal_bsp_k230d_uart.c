/*
 * K230D(摄像头裂缝测量) -> WS63 节点2 串口链路。引脚和协议见 hal_bsp_k230d_uart.h。
 *
 * 实现要点：
 *   1. 接收走中断回调 + 环形缓冲。回调里只搬字节，不做解析、不发帧——
 *      uapi_uart_write 在中断上下文里调有锁重入风险。
 *   2. 解析是逐字节状态机，不假设"一帧一次回调完整到达"。UART 空闲中断
 *      按线路停顿触发，一帧 8 字节可能一次来、也可能拆成两三次，
 *      状态机天然兼容。
 *   3. 超时判活不用"多久没收到字节"，用"多久没收到完整合法帧"：
 *      线路上有噪声字节时，前者会误判成活着。
 */

#include "hal_bsp_k230d_uart.h"
#include "stdio.h"
#include "string.h"
#include "pinctrl.h"
#include "gpio.h"
#include "uart.h"
#include "soc_osal.h"
#include "errcode.h"
#include "common_def.h"

/* UART2 的焊盘。SDK 的 uart_port_config_pinmux() 只对 UART_BUS_2 写
 * GPIO_07_SEL/GPIO_08_SEL，没有别的总线共用这两个脚，所以写死安全。 */
#define K230D_UART_BUS       UART_BUS_2
#define K230D_TX_PIN         GPIO_07
#define K230D_RX_PIN         GPIO_08
/* 引脚功能号。uart_porting.c:136 把 UART_2_MODE 定成 2 */
#define K230D_PIN_MODE       2

/* 接收环。一帧最长 5A A5 LEN TYPE + 8 字节载荷 + CRC = 13，
 * 取 64 是给"一次回调塞进多帧"和解析滞后留余量。 */
#define K230D_RX_RING_SIZE   64

/* 载荷最大 8 字节，另加一个字节放 TYPE，解析时 TYPE 和载荷放在同一块里 */
#define K230D_PAYLOAD_MAX    8

static volatile uint8_t g_rx_ring[K230D_RX_RING_SIZE];
static volatile uint16_t g_rx_head;   /* 中断写 */
static volatile uint16_t g_rx_tail;   /* 主循环读 */

static volatile uint16_t g_crack_centi;
static volatile uint8_t  g_crack_valid;
static volatile uint32_t g_last_frame_j;   /* osal_get_jiffies()，主循环与中断都只做整字读写 */
static volatile uint32_t g_rx_frames;
static volatile uint32_t g_rx_bad;
static volatile uint32_t g_rx_bytes;   /* 原始字节数，诊断用（见头文件说明） */

/*
 * CRC-8/SMBUS：多项式 0x07，初值 0x00，不反转，不异或输出。
 * 查表法是 8 次循环的展开，板上跑无所谓，写成循环省 256 字节 flash。
 */
static uint8_t k230d_crc8(const uint8_t *data, uint16_t len)
{
    uint8_t crc = 0x00;
    uint16_t i;
    uint8_t j;

    for (i = 0; i < len; i++) {
        crc ^= data[i];
        for (j = 0; j < 8; j++) {
            crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x07) : (uint8_t)(crc << 1);
        }
    }
    return crc;
}

static void k230d_rx_callback(const void *buffer, uint16_t length, bool error)
{
    /* 线路错误（帧错/校验错/溢出）时 SDK 仍然把已收到的字节送进来，
     * 这里照单全收——状态机靠 CRC 兜底，坏字节自然会被丢掉。
     * error 参数故意不用：区分"这一批有没有线路错误"对解析没有意义，
     * CRC 才是最终裁判。加 (void) 是因为工程开了 -Werror=unused-parameter。 */
    (void)error;
    const uint8_t *p = (const uint8_t *)buffer;
    uint16_t i;

    if (buffer == NULL || length == 0) {
        return;
    }
    for (i = 0; i < length; i++) {
        g_rx_bytes++;
        uint16_t next = (uint16_t)((g_rx_head + 1) % K230D_RX_RING_SIZE);
        if (next == g_rx_tail) {
            /* 环满：主循环解析跟不上时丢最旧的保护没有意义，直接丢新字节。
             * 一帧才 8 字节、5Hz，正常不可能满；真满了说明主循环卡死，
             * 丢字节比覆盖到一半的帧更安全。 */
            g_rx_bad++;
            continue;
        }
        g_rx_ring[g_rx_head] = p[i];
        g_rx_head = next;
    }
}

/*
 * 开机自检：在切成 UART 之前，把 RX 脚当普通 GPIO 读两次。
 *
 * 目的：不依赖对方发任何数据，就能判断这根线上有没有"活着的外部驱动"。
 * UART 的 TX 空闲时是高电平（3.3V），所以：
 *   开下拉读到高  -> 外面有器件在把它拉高，线接上了，对方多半在正常空闲
 *   开下拉读低、开上拉读高 -> 悬空，没有外部驱动（没接上，或接的是对方的输入脚）
 *   两次都读低    -> 被外部拉死到地（短路/接错脚）
 *
 * 为什么必须查这个：`bytes` 一直是 0 时，"对方没发"和"节点的 UART 收不了"
 * 长得一模一样，光看计数分不出来。这一行把责任直接分到某一侧。
 */
static void k230d_rx_line_probe(void)
{
    (void)uapi_pin_set_mode(K230D_RX_PIN, PIN_MODE_0);
    (void)uapi_pin_set_pull(K230D_RX_PIN, PIN_PULL_TYPE_DOWN);
    (void)uapi_gpio_set_dir(K230D_RX_PIN, GPIO_DIRECTION_INPUT);
    osal_msleep(2);
    uint8_t pd = (uapi_gpio_get_val(K230D_RX_PIN) == GPIO_LEVEL_HIGH) ? 1u : 0u;

    (void)uapi_pin_set_pull(K230D_RX_PIN, PIN_PULL_TYPE_UP);
    osal_msleep(2);
    uint8_t pu = (uapi_gpio_get_val(K230D_RX_PIN) == GPIO_LEVEL_HIGH) ? 1u : 0u;

    printf("[bhm] uart2 rx line probe: pulldown=%u pullup=%u (1=high)\n", pd, pu);
}

void k230d_uart_init(void)
{
    k230d_rx_line_probe();

    /*
     * 把引脚功能选择寄存器（SEL）改前改后各读一次，直接验证"IO7/IO8 是否
     * 真的被切到 UART2"。地址规律：SEL 基址 0x4400d000 + 引脚号×4，
     * 见 uart_porting.c 的 GPIO_07_SEL=0x4400d01c / GPIO_08_SEL=0x4400d020。
     * 同时读 IO1/IO2 做对照：板载 CH340 的日志口是 UART0，那两个应该读到 1。
     * 如果 io7/io8 改完还是 0（GPIO），说明 set_mode 没写进去，UART2 根本没接
     * 到这两个脚上，后面再怎么查线和对方都对不上。
     */
    uint32_t sel1 = 0;
    uint32_t sel2 = 0;
    uint32_t sel7a = 0;
    uint32_t sel8a = 0;
    uint32_t sel7b = 0;
    uint32_t sel8b = 0;
    uapi_reg_read32(0x4400d004u, sel1);
    uapi_reg_read32(0x4400d008u, sel2);
    uapi_reg_read32(0x4400d01cu, sel7a);
    uapi_reg_read32(0x4400d020u, sel8a);

    /* 双保险：uapi_uart_init 内部的 uart_claim_pins 会调
     * uart_port_config_pinmux 写 SEL，这里再显式设一次，防止以后 SDK
     * 改了 claim_pins 的实现而这里没跟上。mode 2 = UART2 功能。 */
    errcode_t pm = uapi_pin_set_mode(K230D_TX_PIN, K230D_PIN_MODE);
    errcode_t rm = uapi_pin_set_mode(K230D_RX_PIN, K230D_PIN_MODE);

    uapi_reg_read32(0x4400d01cu, sel7b);
    uapi_reg_read32(0x4400d020u, sel8b);
    printf("[bhm] pin sel: uart0 io1/io2=0x%x/0x%x  io7=0x%x->0x%x io8=0x%x->0x%x (uart2=2)\n",
           (unsigned)sel1, (unsigned)sel2, (unsigned)sel7a, (unsigned)sel7b,
           (unsigned)sel8a, (unsigned)sel8b);

    uart_pin_config_t pins = {
        .tx_pin = K230D_TX_PIN,
        .rx_pin = K230D_RX_PIN,
        .cts_pin = PIN_NONE,
        .rts_pin = PIN_NONE,
    };
    uart_attr_t attr = {
        .baud_rate = K230D_UART_BAUDRATE,
        .data_bits = UART_DATA_BIT_8,
        .stop_bits = UART_STOP_BIT_1,
        .parity = UART_PARITY_NONE,
    };
    /* rx_buffer 由驱动直接持有，回调里给的就是这块缓冲的地址，
     * 不能是局部变量。环是自己又套的一层，驱动缓冲只要 1 字节：
     * 每来 1 字节就触发一次 IDLE 回调，延迟最低。 */
    static uint8_t rx_byte = 0;
    uart_buffer_config_t buf = {
        .rx_buffer = &rx_byte,
        .rx_buffer_size = sizeof(rx_byte),
    };

    (void)uapi_uart_deinit(K230D_UART_BUS);
    errcode_t ret = uapi_uart_init(K230D_UART_BUS, &pins, &attr, NULL, &buf);
    if (ret != ERRCODE_SUCC) {
        printf("[bhm] k230d uart init fail:0x%x tx:0x%x rx:0x%x\n", ret, pm, rm);
        return;
    }

    errcode_t cb = uapi_uart_register_rx_callback(K230D_UART_BUS,
                                                  UART_RX_CONDITION_MASK_IDLE,
                                                  1, k230d_rx_callback);
    /* 链路判活的起点必须落在"现在"，不能留在 0。g_last_frame_j 初值是 0，
     * 而 link_ok() 判的是 (now - last) <= 2s：开机后头两秒 now 本身就小于 2s，
     * 减 0 得一个很小的数，于是 K230D 一个字节都没送来也报 link:1。
     * 2026-11-05 节点2 启动日志里就出现过一次 link:1 rx:0 bad:0，
     * 之后永远 link:0，看着像"链路抖了一下"，其实是这里没初始化。 */
    g_last_frame_j = osal_get_jiffies();
    printf("[bhm] k230d uart2 ok tx:0x%x rx:0x%x cb:0x%x baud:%u\n",
           pm, rm, cb, (unsigned)K230D_UART_BAUDRATE);
}

void k230d_uart_poll(void)
{
    static uint8_t st = 0;          /* 0=等SOF0 1=等SOF1 2=等LEN 3=收载荷 4=等CRC */
    static uint8_t len = 0;
    static uint8_t payload[K230D_PAYLOAD_MAX + 1];   /* [0]=TYPE，[1..]=载荷 */
    static uint8_t idx = 0;
    uint8_t ack[5];

    while (g_rx_tail != g_rx_head) {
        uint8_t b = g_rx_ring[g_rx_tail];
        g_rx_tail = (uint16_t)((g_rx_tail + 1) % K230D_RX_RING_SIZE);

        switch (st) {
            case 0:
                st = (b == K230D_FRAME_SOF0) ? 1 : 0;
                break;
            case 1:
                if (b == K230D_FRAME_SOF1) {
                    st = 2;
                } else {
                    /* 5A 5A ... 的情况：第二个 5A 可能是下一帧的 SOF0，退回状态 1 */
                    st = (b == K230D_FRAME_SOF0) ? 1 : 0;
                }
                break;
            case 2:
                len = b;
                if (len > K230D_PAYLOAD_MAX) {
                    /* 长度不可能大于 8。超了说明这一帧是垃圾，从头来。 */
                    g_rx_bad++;
                    st = 0;
                } else {
                    idx = 0;
                    st = 3;
                }
                break;
            case 3:
                /* LEN 之后紧跟 TYPE，所以把 type 并进 payload[0] 一起收，
                 * 解析时再拆。这样 CRC 覆盖的区间就是连续的 payload[0..len]。 */
                payload[idx++] = b;
                if (idx >= (uint16_t)(len + 1)) {
                    st = 4;
                }
                break;
            case 4: {
                uint8_t crc = k230d_crc8(payload, (uint16_t)(len + 1));
                if (crc != b) {
                    g_rx_bad++;
                    st = 0;
                    break;
                }
                g_rx_frames++;
                g_last_frame_j = osal_get_jiffies();

                if (payload[0] == K230D_TYPE_CRACK && len == K230D_CRACK_PAYLOAD_LEN) {
                    uint16_t w = (uint16_t)payload[1] | ((uint16_t)payload[2] << 8);
                    g_crack_centi = w;
                    g_crack_valid = payload[3];
                }
                /* 回执。K230D 靠它判断节点在不在线，断链时它的屏幕上会显示断开。 */
                ack[0] = K230D_FRAME_SOF0;
                ack[1] = K230D_FRAME_SOF1;
                ack[2] = 0x00;
                ack[3] = K230D_TYPE_ACK;
                ack[4] = k230d_crc8(&ack[3], 1);
                (void)uapi_uart_write(K230D_UART_BUS, ack, sizeof(ack), 0);
                st = 0;
                break;
            }
            default:
                st = 0;
                break;
        }
    }
}

int k230d_uart_get_crack(uint16_t *centi)
{
    if (g_crack_valid == 0) {
        return -1;
    }
    if ((osal_get_jiffies() - g_last_frame_j) > osal_msecs_to_jiffies(K230D_LINK_TIMEOUT_MS)) {
        return -1;
    }
    if (centi != NULL) {
        *centi = g_crack_centi;
    }
    return 0;
}

int k230d_uart_link_ok(void)
{
    return (osal_get_jiffies() - g_last_frame_j) <= osal_msecs_to_jiffies(K230D_LINK_TIMEOUT_MS);
}

uint32_t k230d_uart_rx_frames(void)
{
    return g_rx_frames;
}

uint32_t k230d_uart_rx_bad(void)
{
    return g_rx_bad;
}

uint32_t k230d_uart_rx_bytes(void)
{
    return g_rx_bytes;
}
