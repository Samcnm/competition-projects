#include "bhm_ws2812.h"
#include "common_def.h"
#include "soc_osal.h"
#include "pinctrl.h"
#include "gpio.h"
#include "errcode.h"

/*
 * WS2812B 单总线驱动。为什么不能照抄 uapi_gpio_set_val：
 * 那个接口每次调用都要做一次 pin→(channel,group,bit) 查表、判方向、
 * 关再开中断，单次开销就已经接近一个 WS2812 位周期（1.25us）。
 * 一个位要"拉高-延时-拉低-延时"，两倍这样的开销直接超出时序窗口，
 * 灯会一个字节都收不对。所以这里初始化时把寄存器地址算一次，
 * 之后每个位只做两次寄存器写。
 *
 * 时序值不写死：WS63 的应用核频率在 160/240MHz 之间随配置变，
 * 写死一套常数换个配置就全错。启动时用 OS tick 标定"空转循环
 * 每秒跑多少圈"，再换算成 0.35us / 0.90us。标定只花约 100ms。
 */

/* GPIO 寄存器布局来自 hal_gpio_v150_regs_def.h：每个 group 0x40 字节，
 * gpio_data_set 在 +0x30、gpio_data_clr 在 +0x34；通道基址见 platform_core.h。 */
#define BHM_GPIO_CH_BASE_0 0x44028000u
#define BHM_GPIO_CH_STRIDE 0x1000u
#define BHM_GPIO_GRP_STRIDE 0x40u
#define BHM_GPIO_DATA_SET_OFF 0x30u
#define BHM_GPIO_DATA_CLR_OFF 0x34u

/* 与 SDK 内部同一个函数，用来把引脚号换算成 (channel, group, bit)。
 * 不自己猜 p/16、p%16 的映射：WS63 的引脚分组在库里，猜错就会去写别的脚的寄存器。 */
extern errcode_t hal_gpio_v150_pin_info_get(pin_t pin, uint32_t *channel, uint32_t *group,
                                           uint32_t *group_pin);

static volatile uint32_t *g_ws_set;
static volatile uint32_t *g_ws_clr;
static uint32_t g_ws_mask;
static uint8_t g_ws_ready;

/* 标定结果：每微秒空转多少圈，以及三种电平宽度对应的圈数 */
static uint32_t g_per_us;
static uint32_t g_t0h;
static uint32_t g_t1h;
static uint32_t g_t0l;
static uint32_t g_t1l;

/* 上一次发出去的颜色，用来跳过重复发送 */
static uint8_t g_cur_r;
static uint8_t g_cur_g;
static uint8_t g_cur_b;
static uint8_t g_cur_valid;

/* 延时循环。标定和正式发送必须是同一个函数、同一种写法，
 * 否则标出来的圈数和实际用的圈数不是一回事。 */
static void ws_spin(uint32_t n)
{
    while (n != 0u) {
        __asm__ volatile("nop");
        n--;
    }
}

/*
 * 标定。用 OS tick 计一段时间，数这段时间里空转了多少圈，
 * 得到"每毫秒多少圈"，换算成每微秒。不依赖 rdcycle 之类可能不实现
 * 的 CSR，也不依赖编译器把 NOP 编成几条指令——测的就是实际执行速度。
 *
 * 至少跑满 100ms 再停：tick 常见是 10ms 一格，100ms 才有 ±5% 的精度，
 * 而 WS2812 对 T1H 的容差是 ±150ns/850ns（约 18%），够用。
 */
static void ws_calibrate(void)
{
    const uint32_t chunk = 1000u;
    const uint32_t max_iters = 20000000u;
    uint32_t iters = 0;

    unsigned long long t0 = osal_get_jiffies();
    do {
        ws_spin(chunk);
        iters += chunk;
    } while (osal_jiffies_to_msecs((unsigned int)(osal_get_jiffies() - t0)) < 100u &&
             iters < max_iters);

    uint32_t ms = osal_jiffies_to_msecs((unsigned int)(osal_get_jiffies() - t0));
    if (ms == 0u) { /* tick 粒度太粗或者被中断打断，给个兜底值免得出 0 */
        ms = 1u;
    }

    uint32_t per_us = iters / (ms * 1000u);
    if (per_us < 8u) { /* 低于 8 圈/us 说明标定失效（正常 24MHz 就到 8，240MHz 约 80） */
        per_us = 8u;
    } else if (per_us > 4000u) {
        per_us = 4000u;
    }
    g_per_us = per_us;

    /* 取数据手册窗口的中间值：T0H 0.35us、T1H 0.90us、周期 1.30us。
     * 低位不要写太短：uapi 的寄存器写本身还有几条指令的开销，
     * 高电平从"写寄存器那一拍"开始算，实际会比这里的圈数略长。 */
    g_t0h = (per_us * 35u) / 100u;
    g_t1h = (per_us * 90u) / 100u;
    g_t0l = (per_us * 95u) / 100u;
    g_t1l = (per_us * 40u) / 100u;
}

void bhm_ws2812_init(void)
{
    g_ws_ready = 0;
    g_cur_valid = 0;
    g_cur_r = 0;
    g_cur_g = 0;
    g_cur_b = 0;

    errcode_t m = uapi_pin_set_mode(BHM_WS2812_PIN, PIN_MODE_0);
    errcode_t d = uapi_gpio_set_dir(BHM_WS2812_PIN, GPIO_DIRECTION_OUTPUT);
    (void)uapi_gpio_set_val(BHM_WS2812_PIN, GPIO_LEVEL_LOW);
    if (m != ERRCODE_SUCC || d != ERRCODE_SUCC) {
        printf("[bhm] ws2812 gpio%d pinmux:0x%x dir:0x%x -> disabled\n", BHM_WS2812_PIN, m, d);
        return;
    }

    uint32_t ch = 0;
    uint32_t grp = 0;
    uint32_t bit = 0;
    errcode_t p = hal_gpio_v150_pin_info_get(BHM_WS2812_PIN, &ch, &grp, &bit);
    if (p != ERRCODE_SUCC || ch > 2u || grp > 7u || bit > 31u) {
        printf("[bhm] ws2812 gpio%d pin info:0x%x ch:%u grp:%u bit:%u -> disabled\n",
               BHM_WS2812_PIN, p, ch, grp, bit);
        return;
    }

    uint32_t base = BHM_GPIO_CH_BASE_0 + (ch * BHM_GPIO_CH_STRIDE) + (grp * BHM_GPIO_GRP_STRIDE);
    g_ws_set = (volatile uint32_t *)(base + BHM_GPIO_DATA_SET_OFF);
    g_ws_clr = (volatile uint32_t *)(base + BHM_GPIO_DATA_CLR_OFF);
    g_ws_mask = (uint32_t)1u << bit;

    ws_calibrate();
    g_ws_ready = 1;
    printf("[bhm] ws2812 gpio%d ch:%u grp:%u bit:%u cal:%u it/us t0h:%u t1h:%u\n",
           BHM_WS2812_PIN, ch, grp, bit, g_per_us, g_t0h, g_t1h);
}

int bhm_ws2812_ready(void)
{
    return (g_ws_ready != 0) ? 1 : 0;
}

/* 发送 24 位。整段关中断：一个位 1.3us，24 位 31us，
 * 中途被调度或中断打断就会把某一位拉长成错误数据。
 * 只在颜色变化时调用，所以关中断的频率是"每次告警状态变化一次"，不是每帧。 */
static void ws_send_grb(uint8_t g, uint8_t r, uint8_t b)
{
    uint32_t bits = ((uint32_t)g << 16) | ((uint32_t)r << 8) | (uint32_t)b;

    unsigned int irq = osal_irq_lock();
    for (int i = 23; i >= 0; i--) {
        if (((bits >> i) & 1u) != 0u) {
            *g_ws_set = g_ws_mask;
            ws_spin(g_t1h);
            *g_ws_clr = g_ws_mask;
            ws_spin(g_t1l);
        } else {
            *g_ws_set = g_ws_mask;
            ws_spin(g_t0h);
            *g_ws_clr = g_ws_mask;
            ws_spin(g_t0l);
        }
    }
    osal_irq_restore(irq);
}

void bhm_ws2812_set(uint8_t r, uint8_t g, uint8_t b)
{
    if (g_ws_ready == 0) {
        return;
    }
    if (g_cur_valid != 0 && g_cur_r == r && g_cur_g == g && g_cur_b == b) {
        return;
    }
    ws_send_grb(g, r, b);
    g_cur_r = r;
    g_cur_g = g;
    g_cur_b = b;
    g_cur_valid = 1;
}

/* 档位配色。亮度统一 40/255，板载灯离得近，全亮晃眼。 */
void bhm_ws2812_set_level(uint8_t level)
{
    switch (level) {
        case 3:
            bhm_ws2812_set(40, 0, 0); /* 红 */
            break;
        case 2:
            bhm_ws2812_set(40, 32, 0); /* 黄 */
            break;
        case 1:
            bhm_ws2812_set(0, 40, 0); /* 绿 */
            break;
        default:
            bhm_ws2812_set(0, 0, 0);
            break;
    }
}

void bhm_ws2812_selftest(void)
{
    if (g_ws_ready == 0) {
        return;
    }
    /* 三个原色各亮一下。跳线没插、时序不对、灯珠坏，三种情况都能从
     * 这一眼的颜色上看出来：全不亮=数据线没通；颜色错乱=时序偏；正常=三次分明。 */
    bhm_ws2812_set(40, 0, 0);
    osal_msleep(250);
    bhm_ws2812_set(0, 40, 0);
    osal_msleep(250);
    bhm_ws2812_set(0, 0, 40);
    osal_msleep(250);
    bhm_ws2812_set(0, 0, 0);
    printf("[bhm] ws2812 selftest done\n");
}