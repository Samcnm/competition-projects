#include "bhm_node.h"
#include "callbacks.h"
#include "../sle_06_bhm_gateway/bhm_protocol.h"
#include "../sle_06_bhm_gateway/bhm_alarm.h"
#include "../sle_06_bhm_gateway/bhm_buzzer.h"
#include "../sle_06_bhm_gateway/bhm_ws2812.h"
#include "common_def.h"
#include "app_init.h"
#include "soc_osal.h"
#include "securec.h"
#include "sle_connection_manager.h"
#include "sle_ssap_client.h"
#include "sle_device_discovery.h"
#include "sle_errcode.h"
#include "i2c.h"
#include "pinctrl.h"
#include "gpio.h"
#include "pwm.h"
#include "adc.h"
#include "adc_porting.h"
#include "errcode.h"
#include "hal_bsp_aht20.h"
#include "hal_bsp_k230d_uart.h"
#include "hal_bsp_ssd1306.h"
#include "hal_bsp_mpu6050.h"
#include "hal_bsp_vl53l1x.h"

#if BHM_HW_NUM != 3
static void bhm_vib_isr_init(void);   /* 定义在 bhm_vib_poll 旁边 */
#endif

/* I2C1：SCL=GPIO_16，SDA=GPIO_15，功能模式 2。AHT20 与 SSD1306 都挂在这条总线上 */
#define BHM_I2C_BUS       1
#define BHM_I2C_SCL_PIN   16
#define BHM_I2C_SDA_PIN   15
#define BHM_I2C_PIN_MODE  2

/*
 * ADC 单次读数，单位 mV。MQ-2 AOUT(CH0) 与 GL5516(CH5) 各读一次，
 * 每次要等一批 FIFO 采样，所以单个通道耗时约 BHM_ADC_SETTLE_MS。
 * 只有 HW3 环境节点用得到（MQ-2/GL5516 都是模拟量），HW1/HW2 一颗 ADC 传感器都没有。
 * 所以整段包在 HW3 分支里——不包的话 -Werror=unused-function 会让 HW1/HW2 直接编不过。
 */
#if BHM_HW_NUM == 3
static volatile uint16_t g_adc_mv;
static volatile uint8_t g_adc_want_ch = ADC_CHANNEL_NONE;

static void bhm_adc_scan_cb(uint8_t ch, uint32_t *buffer, uint32_t length, bool *next)
{
    unused(next);
    /* 关通道时会把整个 FIFO 影子数组倒一遍，上一个通道的残留批次也会回调，
     * 靠通道号过滤掉，否则两个通道交替读会读到对方的旧值。 */
    if (length == 0 || ch != g_adc_want_ch) {
        return;
    }
    g_adc_mv = (uint16_t)buffer[length - 1];
}

static uint16_t bhm_adc_read_mv(uint8_t channel)
{
    adc_scan_config_t cfg = {0};

    g_adc_want_ch = channel;
    g_adc_mv = 0;

    uapi_adc_power_en(AFE_GADC_MODE, true);
    if (uapi_adc_auto_scan_ch_enable(channel, cfg, bhm_adc_scan_cb) != ERRCODE_SUCC) {
        uapi_adc_power_en(AFE_GADC_MODE, false);
        g_adc_want_ch = ADC_CHANNEL_NONE;
        return 0;
    }
    osal_msleep(BHM_ADC_SETTLE_MS);
    /* 关通道这一步才会同步触发 hal_adc_fifo_data_2_voltage，把采样换算成 mV */
    (void)uapi_adc_auto_scan_ch_disable(channel);
    uapi_adc_power_en(AFE_GADC_MODE, false);

    g_adc_want_ch = ADC_CHANNEL_NONE;
    return g_adc_mv;
}
#endif /* BHM_HW_NUM == 3 */

/*
 * 板载蜂鸣器驱动在共用的 bhm_buzzer.c 里，和网关编同一个文件。
 * 这里不再放一份：分成两份迟早出现"节点按 L2 的节奏响、网关按 L1 响"。
 * 起停与告警节奏分别对应 bhm_buzzer_poll / bhm_buzzer_alarm_poll。
 */

/*
 * 告警指示灯 = EXB 板 LED1。**LED1 是 WS2812B 全彩灯珠，不是普通 LED**，
 * 所以这里走 bhm_ws2812 发 24 位 GRB 时序，而不是把 GPIO 拉高拉低。
 * 2026-11-06 那版直接 uapi_gpio_set_val 上板不亮就是这个原因：脚选对了，
 * 驱动方式错了——WS2812B 只认 800kHz 单总线数字波形。
 *
 * 颜色按档位：L1 绿 / L2 黄 / L3 红 / 解除灭。亮度压到 40/255，
 * 板载灯珠离得近，全亮刺眼。只有颜色变化才真正发一帧，主循环每 200ms
 * 无脑调用也不会把 31us 的关中断窗口用掉。
 * 和蜂鸣器一样只有一个所有者：bhm_alarm_led_poll，别在别处直接碰这个脚。
 */
#if BHM_ALARM_LED_PIN != 0xFF
static void bhm_alarm_led_init(void)
{
    bhm_ws2812_init();
}

static void bhm_alarm_led_poll(uint8_t level)
{
    /* 配色统一在 bhm_ws2812_set_level 里，节点和网关同一套灯语 */
    bhm_ws2812_set_level(level);
}

/* 上电自检：红绿蓝各亮一下。跳线没插/时序偏/灯珠坏，三种情况一眼能分。 */
static void bhm_alarm_led_selftest(void)
{
    bhm_ws2812_selftest();
}
#else
/* 没接灯时三个函数退化成空操，main 里的调用点不用跟着改 */
static void bhm_alarm_led_init(void)
{
}

static void bhm_alarm_led_poll(uint8_t level)
{
    unused(level);
}

static void bhm_alarm_led_selftest(void)
{
}
#endif

/* 末字节跟 node_id 绑定，多块节点板同时上电时地址不撞车 */
static unsigned char local_addr[SLE_ADDR_LEN] = {0x01, 0x01, 0x01, 0x01, 0x01, BHM_NODE_ID};

uint16_t g_conn_id = 0;
uint16_t g_property_handle = 0;
volatile uint8_t g_ready = 0;
volatile uint8_t g_registered = 0;

static sle_announce_seek_callbacks_t g_sle_announce_seek_cbk = {0};
static sle_connection_callbacks_t g_connect_cbk = {0};
static ssapc_callbacks_t g_sle_ssapc_cbk = {0};

/* 组帧并写到网关特征上。返回 ERRCODE_SUCC 表示协议栈已接纳 */
static int bhm_send_frame(uint8_t type, const uint8_t *payload, uint8_t payload_len)
{
    if (!g_ready || g_property_handle == 0) {
        return ERRCODE_FAIL;
    }

    uint8_t frame[BHM_FRAME_MAX_LEN];
    int frame_len = bhm_frame_pack(frame, sizeof(frame), BHM_NODE_ID, type, payload, payload_len);
    if (frame_len < 0) {
        printf("[%s] pack fail, type:%02x len:%d\n", __FUNCTION__, type, payload_len);
        return ERRCODE_FAIL;
    }

    ssapc_write_param_t param = {0};
    param.handle = g_property_handle;
    param.type = SSAP_PROPERTY_TYPE_VALUE;
    param.data_len = (uint16_t)frame_len;
    param.data = frame;

    errcode_t ret = ssapc_write_req(0, g_conn_id, &param);
    if (ret != ERRCODE_SUCC) {
        printf("[%s] write fail:%x\n", __FUNCTION__, ret);
    }
    return (int)ret;
}

static int bhm_send_register(void)
{
    bhm_register_t reg = {0};
    reg.node_id = BHM_NODE_ID;
    reg.hw_type = BHM_NODE_HW_TYPE;
    reg.fw_ver = BHM_NODE_FW_VER;

    int ret = bhm_send_frame(BHM_MSG_REGISTER, (const uint8_t *)&reg, sizeof(reg));
    if (ret == ERRCODE_SUCC) {
        printf("[bhm] register sent, id:%d hw:%02x fw:%02x\n", BHM_NODE_ID, reg.hw_type, reg.fw_ver);
    }
    return ret;
}

static int bhm_send_heartbeat(void)
{
    return bhm_send_frame(BHM_MSG_HEARTBEAT, NULL, 0);
}

/*
 * OLED 在不在。三块板的屏都可能是空的（EXB 板 LCD1 座不插屏很常见），
 * ssd1306_init 第一条写 0x3C 的命令返回非 0 就是不在。
 *
 * 2026-11-12 实测（节点2 没插屏）：不在还继续刷的话，SSD1306 驱动每次 I2C
 * 失败都 printf 一条，一秒三十多条，把主循环彻底堵死——连 [bhm] 自己的读数行
 * 和遥测都发不出去，串口上只剩刷屏的 I2cWrite failed。所以三种形态都要判。
 */
static int g_oled_on;

/*
 * 初始化 OLED，并处理"屏不在位"。
 *
 * 屏不在座时第一次写就会失败；SDK 的 I2C 轮询路径在地址段直接返回、一个 STOP
 * 都不发，控制器停在"已发起未收尾"，**同一条总线后面的器件全部跟着超时**
 * （0x80001313）。节点2 的 VL53L1X 就在同一条 bus1 上，会被一起拖死。
 * 所以屏不在位要做两件事：① 关掉后续刷新；② deinit + 重拉控制器救回总线。
 */
static void bhm_oled_try_init(const char *boot_text)
{
    uint32_t oled = ssd1306_init();
    printf("[bhm] oled init:0x%x\n", oled);
    if (oled != ERRCODE_SUCC) {
        printf("[bhm] oled absent, screen off + i2c bus reset\n");
        g_oled_on = 0;
        (void)uapi_i2c_deinit(BHM_I2C_BUS);
        (void)uapi_i2c_master_init(BHM_I2C_BUS, BHM_I2C_SPEED, 0);
        return;
    }
    g_oled_on = 1;
    ssd1306_cls();
    ssd1306_show_mix(0, 0, boot_text);
}

/*
 * 环境节点（HW3）：AHT20 温湿度(0x38)，同挂 I2C1(bus 1)。
 * 板上另一颗 I2C 器件是 0x3C 的 SSD1306 小 OLED（EXB 板 LCD1），MQ-2/PIR/GL5516 都不走 I2C。
 */

static void bhm_sensors_init(void)
{
    uapi_pin_set_mode(BHM_I2C_SCL_PIN, BHM_I2C_PIN_MODE);
    uapi_pin_set_mode(BHM_I2C_SDA_PIN, BHM_I2C_PIN_MODE);
    uapi_pin_set_pull(BHM_I2C_SCL_PIN, PIN_PULL_TYPE_UP);
    uapi_pin_set_pull(BHM_I2C_SDA_PIN, PIN_PULL_TYPE_UP);

    /*
     * 蜂鸣器和告警灯必须先于所有传感器配好。
     *
     * 这里原来放在函数最末尾，注释还写着"最先配好"——自相矛盾，而且是真的坑：
     * 节点3 分支在 `uapi_i2c_master_init` 返回非 SUCC 时直接 return（见下面
     * HW3 那段），一 return 就跳过了末尾的 bhm_alarm_led_init()，
     * bhm_ws2812_init() 没跑、g_ws_ready 恒 0，之后 bhm_ws2812_set_level()
     * 全变成空操作——表现就是"蜂鸣器会响，LED1 永远不亮"。
     * 两个初始化都不依赖 I2C，没有任何理由排在传感器后面。
     */
    bhm_buzzer_init();
    bhm_alarm_led_init();

#if BHM_HW_NUM == 2
    /*
     * 裂缝节点：I2C1 上现在有 OLED(0x3C) 和 VL53L1X(0x29/0x30)。
     * 总线由这里自己拉起来——VL53L1X 驱动内部也会 init 一次同一个 bus，
     * 但 SDK 对重复 init 返回 ERRCODE_I2C_ALREADY_INIT(0x80001301) 无害。
     */
    uint32_t i2c = uapi_i2c_master_init(BHM_I2C_BUS, BHM_I2C_SPEED, 0);
    printf("[bhm] i2c bus%d init:0x%x\n", BHM_I2C_BUS, i2c);

    bhm_oled_try_init("节点2 启动");

    /*
     * VL53L1X：只挂一颗，XSHUT 脚没接，走单颗入口（默认地址 0x29）。
     * init 里会打 mode / timingbudget / intermeasurement / pll 四行，驱动修好
     * 没有全看这几行就知道。
     */
    int vl_n = vl53l1x_init_one(VL53L1X_I2C_ADDR);
    printf("[bhm] vl53l1x init:%d (0 = 一颗在线)\n", vl_n);

    /* SW-420 的数字量脚。uapi_gpio_set_dir 只设方向、不碰引脚复用，WS63 上
     * HAL_PIO_FUNC_GPIO = PIN_MODE_0，不显式切回去脚可能留在别的功能上，
     * set_dir 照样返回 0 但电平读不回来（SDK 自己的 base_10_ir 用 GPIO_13
     * 做输入时也是 pin_set_mode + set_pull + set_dir 三件套齐全）。 */
    errcode_t pm = uapi_pin_set_mode(BHM_VIB_PIN, PIN_MODE_0);
    errcode_t pl = uapi_pin_set_pull(BHM_VIB_PIN, PIN_PULL_TYPE_UP);
    errcode_t v = uapi_gpio_set_dir(BHM_VIB_PIN, GPIO_DIRECTION_INPUT);
    printf("[bhm] vib gpio%d mode:0x%x pull:0x%x dir:0x%x\n", BHM_VIB_PIN, pm, pl, v);
    bhm_vib_isr_init();

    /* K230D 串口链路（UART2，GPIO_7/GPIO_8）。裂缝宽度从这条路进来。 */
    k230d_uart_init();
#elif BHM_HW_NUM == 3
    uint32_t r = uapi_i2c_master_init(BHM_I2C_BUS, BHM_I2C_SPEED, 0);
    printf("[bhm] i2c bus%d init:0x%x\n", BHM_I2C_BUS, r);
    /* ALREADY_INIT(0x80001301) 不是错误：总线已被别人拉起来，SDK 走"只设波特率"
     * 的近路直接返回。把它当失败会让整个分支提前 return，本节的传感器全部不初始化。 */
    if (r != ERRCODE_SUCC && r != ERRCODE_I2C_ALREADY_INIT) {
        return;
    }

    /* OLED 挂在同一条 bus1 上(0x3C)，总线已经拉起来了，直接初始化 */
    bhm_oled_try_init("节点3 启动");

    /* AHT20_Init 内含软复位 + 校准，必须排在 i2c 拉起来之后 */
    errcode_t a = AHT20_Init();
    printf("[bhm] AHT20 init:0x%x\n", a);

    /* ADC 通道自己会配 GPIO_07/12 的复用，这里不用提前 uapi_pin_set_mode */
    errcode_t d = uapi_adc_init(ADC_CLOCK_NONE);
    printf("[bhm] adc init:0x%x\n", d);

    /* MQ-2 数字量脚。uapi_gpio_set_dir 只设方向、不碰引脚复用，WS63 上不显式
     * 切回 GPIO 功能的话，脚可能留在别的功能上，set_dir 照样返回 0 但电平读不回
     * 来（节点2 的 GPIO_13 就这么栽过，节点3 的 GPIO_8/GPIO_14 当时有同样的
     * 隐患，本轮一起补齐）。 */
    errcode_t sm = uapi_pin_set_mode(BHM_SMOKE_PIN, PIN_MODE_0);
    errcode_t sp = uapi_pin_set_pull(BHM_SMOKE_PIN, PIN_PULL_TYPE_UP);
    errcode_t s = uapi_gpio_set_dir(BHM_SMOKE_PIN, GPIO_DIRECTION_INPUT);
    printf("[bhm] smoke gpio%d mode:0x%x pull:0x%x dir:0x%x\n", BHM_SMOKE_PIN, sm, sp, s);

    errcode_t pm = uapi_pin_set_mode(BHM_PIR_PIN, PIN_MODE_0);
    errcode_t pp = uapi_pin_set_pull(BHM_PIR_PIN, PIN_PULL_TYPE_UP);
    errcode_t p = uapi_gpio_set_dir(BHM_PIR_PIN, GPIO_DIRECTION_INPUT);
    printf("[bhm] pir gpio%d mode:0x%x pull:0x%x dir:0x%x\n", BHM_PIR_PIN, pm, pp, p);
#else
    /*
     * 倾斜振动节点（HW1）：MPU6050 模块出倾角与加速度，SW-420 出振动开关量。
     * 两者都是外接模块，不占用套件里 WEAR 扩展板的位置（2026-11-05 用户确认：
     * "都不用 WEAR 扩展板，用的是 MPU6050 模块和 SW20"）。
     *
     * 原来这一支读的是 SHT20 + AP3216C——套件里根本没有这两颗芯片，读回来
     * 全是 0，节点1 从落地那天起上报的就是一座 0℃/0%RH 的假楼。现已换成真传感器。
     */
    uint32_t r = uapi_i2c_master_init(BHM_I2C_BUS, BHM_I2C_SPEED, 0);
    printf("[bhm] i2c bus%d init:0x%x\n", BHM_I2C_BUS, r);
    /* ALREADY_INIT(0x80001301) 不是错误：总线已被别人拉起来，SDK 走"只设波特率"
     * 的近路直接返回。把它当失败会让整个分支提前 return，本节的传感器全部不初始化。 */
    if (r != ERRCODE_SUCC && r != ERRCODE_I2C_ALREADY_INIT) {
        return;
    }

    /* MPU6050 先认，OLED 后认。
     *
     * OLED 是选配件：座上没插屏时 ssd1306_init() 对 0x3C 的写会被 NACK，而
     * SDK 的轮询路径（i2c_poll_write -> I2C_CTRL_WRITE_PREPARE）在地址段就
     * 返回、整个事务一个 STOP 都不发，总线停在"已发起未收尾"的状态。模块认
     * 址放在这种状态后面去做，是拿一个刚从 NACK 里出来的总线去抢新事务。
     * 先把模块认下来，再让可选的屏去碰总线，两边都不受对方影响。
     *
     * pinmux 不用担心：函数开头那四行已经把 SCL/SDA 切到 I2C 复用并上拉了，
     * 不再依赖 ssd1306_init() 代劳。 */
    errcode_t m = mpu6050_init(BHM_I2C_BUS);
    printf("[bhm] mpu6050 init:0x%x\n", m);

    bhm_oled_try_init("节点1 启动");

    /* SW-420 的数字量脚。同节点2：uapi_gpio_set_dir 只设方向、不碰引脚复用，
     * WS63 上 HAL_PIO_FUNC_GPIO = PIN_MODE_0，不显式切回去脚可能留在别的功能上，
     * set_dir 照样返回 0 但电平读不回来。 */
    errcode_t vm = uapi_pin_set_mode(BHM_VIB_PIN, PIN_MODE_0);
    errcode_t vp = uapi_pin_set_pull(BHM_VIB_PIN, PIN_PULL_TYPE_UP);
    errcode_t v = uapi_gpio_set_dir(BHM_VIB_PIN, GPIO_DIRECTION_INPUT);
    printf("[bhm] vib gpio%d mode:0x%x pull:0x%x dir:0x%x\n", BHM_VIB_PIN, vm, vp, v);
    bhm_vib_isr_init();

    /* 节点1 上没接 MQ-2，GPIO_8 是悬空脚——这里不采样烟雾，否则悬空脚会把
     * flags 顶成 SMOKE，节点每秒误报并蜂鸣个没完。原来的占位分支在这里踩过。 */
#endif
    /* 蜂鸣器/告警灯的初始化已提到函数开头，见那里的注释 */
}

/*
 * 裂缝节点的数据从哪来（2026-11-05 改，VL53L1X 整条路线已拆）。
 *
 * WS63 上没有摄像头也没有跑分割模型的算力，裂缝宽度改由 K230D 出：
 * K230D 用摄像头 + YOLO11n-seg 分割 + 灰度剖面 FWHM 测出宽度，通过 UART
 * 发给本节点（见 hal_bsp_k230d_uart.c）。本节点只做"收帧 + 阈值判定 +
 * 本地声光 + 上云"，不参与测量。
 *
 * 原来这条路是 VL53L1X ToF：传感器对着缝隙，读回来的距离当缝宽。
 * 曾整块删除过，2026-11-06 又加回来（hal_bsp_vl53l1x.c 已重修，见该文件顶部）。
 * 删除时给的判据是"目标贴镜头或低于最小量程，属于光学问题，改固件改不动"
 * ——这个结论是错的，实际原因见 hal_bsp_vl53l1x.c 里 vl_sensor_prep 的注释：
 * 旧驱动把相位校准超时寄存器写坏了，跟光路、跟目标距离都没关系。
 *
 * 现在两条腿并存，各管一个字段：
 *   K230D（UART，视觉）-> crack_width，主力，0~20mm 的毫米级缝只有它测得了
 *   VL53L1X（I2C，ToF）-> crack_width2，辅证 + 大量程兜底
 *
 * 为什么 ToF 只能当辅证：VL53L1X 数据手册（DocID031281 Rev 3 §3.3）写明
 * "最小量程 4 cm，短于此值能探测到目标但测量不准"，且 Table 6/7/8 的测距误差
 * 是 ±20mm（暗场）/ ±25mm（环境光）。房屋模型的缝只有 0~20mm，整个量程比
 * 传感器自身误差还小，所以 ToF 读数只能看趋势、不能当绝对值。缝宽放大到
 * 50mm 以上之后 ToF 才转正，届时把 BHM_VL_DISTANCE_MODE 留着、把告警表里
 * CRACK_B 从 BHM_CH_NONE 改成 BHM_CH_ANALOG 即可。
 *
 * crack_width 单位 0.01mm，K230D 那边已经换算好直接发过来，
 * 本节点不再做任何缩放——少一次换算少一个能错的地方。
 *
 * 闸门：链路活着且这一帧自带 valid=1 才置 BHM_FLAG_CRACK_VALID。
 * K230D 没接、掉电、或者这一帧没测出裂缝时都不置位，网关侧裂缝通道
 * 从置位那一刻起才可能判超阈。传感器不可信时永远不误报。
 */

#if BHM_HW_NUM == 2
/*
 * 裂缝节点：K230D 出裂缝宽度（UART），VL53L1X 出距离（I2C），SW-420 出振动开关量。
 * 单项失败只留 0，不丢整帧——遥测帧里其余字段仍然有效。
 */

/* 最近一次 ToF 读数的原始状态、距离和峰值信号率，只用于日志诊断和 OLED 显示。
 * I2C 读失败时保持上一次的值不变，所以日志里看到的是"最后一次成功的读"，
 * 不会因为瞬时 ACK 错刷成 0 让人误判成掉线。 */
static uint16_t g_vl_last_mm = 0;
static uint8_t g_vl_last_status = 0xFF;
static uint16_t g_vl_last_sig = 0;

static void bhm_read_sensors(bhm_telemetry_t *tel)
{
    /* K230D 每 200ms 发一帧，这里 1s 读一次最新值就够了：
     * 上云周期是 2s，裂缝是慢变量，发得再快平台也看不出差别。 */
    uint16_t centi = 0;
    if (k230d_uart_get_crack(&centi) == 0) {
        tel->crack_width = centi;
        tel->flags |= BHM_FLAG_CRACK_VALID;
    }

    /*
     * VL53L1X：距离 mm -> 0.01mm 存进 crack_width2。
     *
     * rng_st 是驱动翻译过的用户状态（不是 0x0089 的原始值）：0 = 有效测距，
     * 255 = 该码无定义/从机不在，其余是各类测量失败。只有 0 才取值。
     *
     * 注意这里**不再要求 mm > 0**：缝完全闭合时距离本来就是 0mm，
     * 加这个条件会把"闭合"误判成"没测到"，屏上显示"读数无效"而实际是 0。
     * 死传感器也不会漏进来——从机不在时 writeread 返回 SUCC 加一缓冲区 0，
     * 原始 0 经 status_rtn 表翻译成 255，过不了 rng_st == 0 这一关。
     *
     * 裂缝判据（2026-11-06 用户定）：传感器平贴模型表面、镜头朝向实体材料，
     * 缝闭合读 0mm，缝一开才有距离。所以 crack_width2 == 0 就是"没裂缝"，
     * 非零即报警（阈值见 bhm_alarm.c [2] 表，enter[1] = 10 即 1mm）。
     * 这里置的是 CRACK2_VALID（bit1），不是 CRACK_VALID（bit6）：
     * 后者归 K230D 那条腿。两个位分开之后，云端才能分清"ToF 测到 0mm（缝闭合）"
     * 和"ToF 没数据"——两者在数值上都是 0。
     * 两个位都不置时 bhm_alarm_eval 的裂缝闸门关着，通道按正常处理，不会误报。
     * 这里**没有 mm >= 40 的下限**：那个下限是给"传感器退后 50mm 测缝"的路线
     * 挡 4cm 以下垃圾值用的，而本测点整个量程就是 0~20mm，加上限通道永不生效。
     */
    uint16_t mm = 0;
    uint8_t rng_st = 0xFF;
    if (vl53l1x_read_status(VL53L1X_ADDR_B, &rng_st) == 0 &&
        vl53l1x_read_mm(VL53L1X_ADDR_B, &mm) == 0) {
        if (rng_st == 0) {
            tel->crack_width2 = (uint16_t)(mm * 10);   /* mm -> 0.01mm */
            tel->flags |= BHM_FLAG_CRACK2_VALID;
        }
        g_vl_last_status = rng_st;
        g_vl_last_mm = mm;
    }

    /* SW-420 常态输出低，振动时输出高。原始电平单独打出来，脚没配对时
     * 一眼能看出来（pinmux 漏设时 set_dir 返回 0 但读回来恒低）。 */
    uint8_t vib_raw = (uapi_gpio_get_val(BHM_VIB_PIN) == GPIO_LEVEL_HIGH) ? 1 : 0;
    if (vib_raw) {
        tel->flags |= BHM_FLAG_VIB;
    }
    /* link 是 K230D 串口链路，不是 NearLink 链路——两个分开打，
     * 不然"节点掉了"和"摄像头掉了"看起来是同一条故障。
     * tof 那三个数是给"距离读到 0"定位用的：st 是翻译后的用户状态
     * （0 有效 / 255 无定义），kcps 分清光路通不通——信号接近 0 是光路
     * 不通，信号很大是目标贴镜头近场饱和。 */
    uint16_t sig = 0;
    vl53l1x_read_signal_kcps(VL53L1X_ADDR_B, &sig);
    g_vl_last_sig = sig;
    /* bytes 是收到过的原始字节总数：bytes=0 说明线上一个字节都没有（接线/引脚），
     * bytes 在涨而 rx 不涨说明有数据但解析不出来（波特率/TX-RX 接反/格式不对）。
     * rx/bad 这两个数单独看不出来这个区别，波特率错时它们也会一直停在 0。 */
    printf("[bhm] k230d link:%u crack:%u(0.01mm) tof:%umm st:0x%02x sig:%ukcps vib gpio%d raw:%u rx:%u bad:%u bytes:%u\r\n",
           (unsigned)(k230d_uart_link_ok() ? 1 : 0),
           (unsigned)tel->crack_width, (unsigned)g_vl_last_mm,
           (unsigned)g_vl_last_status, (unsigned)sig,
           BHM_VIB_PIN, (unsigned)vib_raw,
           (unsigned)k230d_uart_rx_frames(), (unsigned)k230d_uart_rx_bad(),
           (unsigned)k230d_uart_rx_bytes());
}
#elif BHM_HW_NUM == 3
/*
 * 环境节点（HW3）= EXB 板 + HOME 板叠插。只测环境，不测结构：
 *   AHT20    I2C1 0x38（EXB 板 U1）          -> temperature / humidity
 *   MQ-2     AOUT=GPIO_7(ADC CH0) 模拟量     -> crack_width（字段复用，见协议头注释）
 *   MQ-2     DOUT=GPIO_8 数字量，低有效      -> BHM_FLAG_SMOKE
 *   PIR      GPIO_14                         -> BHM_FLAG_PIR
 *   GL5516   GPIO_12(ADC CH5) 光敏电阻分压   -> light
 *
 * 没有 MPU6050、没有 SW-420：倾角/振动是节点1（BHM_HW_TILT_VIB）的活，
 * 裂缝是节点2（BHM_HW_CRACK）的活，环境节点只出温度/湿度/烟雾。
 * 2026-11-06 按用户确认删掉——板上本来就没焊这两颗，之前那版是照节点1
 * 抄的分支，开机 banner 里从来没有 mpu6050/vib gpio13 两行就是证据。
 * 单项失败只留 0，不丢整帧——遥测帧里其余字段仍然有效。
 */

static void bhm_read_sensors(bhm_telemetry_t *tel)
{
    float temp = 0.0f;
    float humi = 0.0f;
    if (AHT20_ReadData(&temp, &humi) == ERRCODE_SUCC) {
        tel->temperature = (int16_t)(temp * 100);   /* 0.01 摄氏度 */
        tel->humidity = (uint16_t)(humi * 100);     /* 0.01 %RH */
    }

    tel->light = bhm_adc_read_mv(BHM_LIGHT_ADC_CH);        /* GL5516 分压，mV */
    tel->crack_width = bhm_adc_read_mv(BHM_SMOKE_ADC_CH);  /* MQ-2 AOUT，mV */

    /* PIR 常态输出低，有人经过时拉高 */
    if (uapi_gpio_get_val(BHM_PIR_PIN) == GPIO_LEVEL_HIGH) {
        tel->flags |= BHM_FLAG_PIR;
    }

    /*
     * MQ-2 数字量低有效：LM393 开集输出，气体超阈时导通把 DOUT 拉低。
     * 这里只置标志，不直接蜂鸣——蜂鸣器归告警 FSM 一个所有者
     * （bhm_buzzer_alarm_poll），各读各的会抢同一个 PWM 组，听起来忽快忽慢。
     */
    if (uapi_gpio_get_val(BHM_SMOKE_PIN) == GPIO_LEVEL_LOW) {
        tel->flags |= BHM_FLAG_SMOKE;
    }
}
#else
/*
 * 倾斜振动节点（HW1）：MPU6050 模块出倾角与加速度，SW-420 出振动开关量。
 * 不接 MQ-2，所以不采样烟雾——GPIO_8 是悬空脚，采样它会把 flags 顶成
 * SMOKE，节点每秒误报并蜂鸣个没完。
 */
static void bhm_read_sensors(bhm_telemetry_t *tel)
{
    mpu6050_motion_t motion = { 0 };
    if (mpu6050_read_motion(&motion) == ERRCODE_SUCC) {
        tel->tilt_pitch = motion.pitch;
        tel->tilt_roll = motion.roll;
        tel->vibration = motion.vib_mg;

        /*
         * 上电自动去皮（仅节点1）。把"房屋水平摆放"这个姿态记成零倾斜基准。判据是连续
         * 几次读数的去重力幅值都够小——模块被安静地放着才算数，在手上接电不会把错误
         * 姿态焊成基准，那样参考姿态就不在 0° 上了。
         *
         * 不这么做的话：绝对倾角会把模块粘贴角度、桌面水平度、房屋底座水平度一起吃
         * 进去，实测水平摆放稳定读 0.9°，落在倾角通道 L1 的滞环死区（0.4°~1.0°）里
         * 永久锁档，蜂鸣器响个不停。去皮之后参考姿态恒读 0.00°，阈值才是真正的
         * "房屋相对安装姿态倾斜了多少"。
         *
         * 只给节点1：本函数在 `#if BHM_HW_NUM == 2` 的 #else 分支里，节点3 同样会编到。
         * 节点3 的模块已固定上墙，[3] 表取的是 20/50/100 的绝对工程值，语义不能悄悄
         * 换成相对基准——那个节点已经上板验证过，不动它。
         *
         * 整段放在读成功的分支里：读失败时 tel->vibration 还是上一拍的旧值，
         * 拿它判稳定会把失败也当成稳定，每秒白发一次 tare_set 的 I2C 事务。
         */
#if BHM_HW_NUM == 1
        if (!mpu6050_tared()) {
            static uint8_t tare_cnt;
            if (tel->vibration <= BHM_TARE_STABLE_MG) {
                tare_cnt++;
            } else {
                tare_cnt = 0;
            }
            if (tare_cnt >= BHM_TARE_STABLE_N) {
                tare_cnt = 0;
                mpu6050_tare_set();
                if (mpu6050_tared()) {
                    /* 打出去皮前那一拍的绝对角，出错时能看出基准建歪了没有 */
                    printf("[bhm] tilt tare ok, ref abs pitch:%d roll:%d, 水平摆放即 0.00 度\r\n",
                           (int)tel->tilt_pitch, (int)tel->tilt_roll);
                }
            }
        }
#endif /* BHM_HW_NUM == 1 */
    } else {
        printf("[bhm] mpu6050 read fail, addr 0x%02x\r\n", (unsigned)mpu6050_addr());
        /*
         * 认不到模块时每 5 秒重探一次（本函数 1 秒一拍）。模块从落地那天起
         * 就没通过一次，接线、供电、插没插都是现场才能改的东西——重探让
         * "改完再看串口"成立，不用每次重新烧录重启。探到就自动开始出数。
         *
         * errcode 由 mpu6050_init() 打出来，三种值三种修法：
         *   0x80001314 ACK_ERR  地址发出去了没人应答 -> 模块没上电 / GND 没共 /
         *                       SDA-SCL 接反 / 模块坏了
         *   0x80001313 TIMEOUT  总线挂住 -> 从机把 SDA 拉死了，或上拉太弱
         *   0x80001300 NOT_INIT 总线没拉起来 -> uapi_i2c_master_init 失败
         */
        static uint8_t reprobe;
        if (++reprobe >= 5) {
            reprobe = 0;
            printf("[bhm] mpu6050 reprobe 0x68/0x69\r\n");
            (void)mpu6050_init(BHM_I2C_BUS);
        }
    }

    /* SW-420 常态输出低，受振时输出高。原始电平单独打出来，脚没配对时
     * 一眼能看出来（pinmux 漏设时 set_dir 返回 0 但读回来恒低）。 */
    uint8_t vib_raw = (uapi_gpio_get_val(BHM_VIB_PIN) == GPIO_LEVEL_HIGH) ? 1 : 0;
    if (vib_raw) {
        tel->flags |= BHM_FLAG_VIB;
    }
    printf("[bhm] vib gpio%d raw:%u pitch:%d roll:%d acc:%u mg\r\n",
           BHM_VIB_PIN, (unsigned)vib_raw, (int)tel->tilt_pitch, (int)tel->tilt_roll,
           (unsigned)tel->vibration);
}
#endif /* BHM_HW_NUM == 2 */

/*
 * ssd1306_show_mix() 只写字符串本身占的那几列，不会把一行剩下的列清掉。
 * 于是"裂缝 528.3mm"下一秒变成"裂缝 5.0mm"时，尾部会留着上一行的残影；
 * "告警 L3 裂缝"恢复成"正常"时更明显——"正常"只占 32 列，右边半行都是旧的。
 * 这里按字宽把行尾补空格补满 128 列：空格在字库里是全 0，等于把那几列刷干净。
 * 字宽必须和 ssd1306_show_mix 的计法一致：汉字 16 列、ASCII 6 列。
 */
static void bhm_oled_pad_line(char *line, size_t cap)
{
    size_t i = 0;
    uint16_t w = 0;
    while (line[i] != '\0' && i + 1 < cap) {
        unsigned char c = (unsigned char)line[i];
        if (c < 0x80) {
            w += 6;
            i += 1;
        } else {
            w += 16;
            i += (c >= 0xF0) ? 4 : ((c >= 0xE0) ? 3 : 2);
        }
    }
    while (w < 128 && i + 1 < cap) {
        line[i++] = ' ';
        w += 6;
    }
    line[i] = '\0';
}

#if BHM_HW_NUM == 1
/*
 * 倾斜振动节点 OLED 本地台账。全中文，字库只有 16x16 一种汉字字号，
 * 一行恒 16 像素、屏幕 64 像素高只放得下 4 行。
 *
 * 四行：第 0 行是告警档位和责任通道（本地声光预警的一部分），
 * 1~3 行是这个节点仅有的三个量——倾斜角、加速度、SW-420 振动开关。
 * 三项各占一行不挤：倾斜角去皮之后只有一个数（相对安装基准转过的角度），
 * 加速度和振动一个是模拟量幅值、一个是开关量状态，挤一行标签会缩成单字。
 */
static const char *bhm_alarm_ch_cn(int ch)
{
    switch (ch) {
        case BHM_CH_TILT:
            return "倾角";
        case BHM_CH_ACC:
            return "加速度";
        case BHM_CH_VIB:
            return "振动";
        default:
            /* 节点1 只可能报上面三种，其余是编译期就关掉的通道，落到英文名兜底 */
            return bhm_alarm_ch_name(ch);
    }
}

static void bhm_oled_update(const bhm_telemetry_t *tel, const bhm_alarm_result_t *res)
{
    char line[24];

    /* 座上没插屏就不刷。见 g_oled_on 的注释：继续刷会让 SSD1306 驱动每次
     * I2C 失败都 printf 一条，一秒四行把串口日志整个淹掉。 */
    if (!g_oled_on) {
        return;
    }

    /* 告警行给出档位和责任通道，现场不用猜"现在到底算不算报警、因为什么" */
    if (res->level == 0) {
        snprintf(line, sizeof(line), "正常");
    } else {
        snprintf(line, sizeof(line), "告警 L%d %s", (int)res->level, bhm_alarm_ch_cn(res->ch));
    }
    bhm_oled_pad_line(line, sizeof(line));
    ssd1306_show_mix(0, 0, line);

    /* 倾斜角整行。去皮之后 tilt_pitch 就是"相对安装基准转过的角度"（0..180°），
     * tilt_roll 恒 0 不再有信息量，所以只显示一个数：房屋水平摆放时是 0.00°，
     * 倒下 90° 时约 95°。单位 0.01°，屏上按度显示到小数两位。
     * 小数位必须单独取绝对值：int16 直接 %100，负数会得到负的小数位，
     * 打出来是 "0.-2" 这种。%02d 补零，-0.05 不会是 "-0.5" 和 "-0.50" 跳宽。 */
    int p = tel->tilt_pitch;
    int pf = p % 100;
    if (pf < 0) {
        pf = -pf;
    }
    snprintf(line, sizeof(line), "倾斜 %d.%02d 度", p / 100, pf);
    bhm_oled_pad_line(line, sizeof(line));
    ssd1306_show_mix(0, 1, line);

    /* 加速度整行。单位 mg，是去重力后的合加速度幅值——建筑振动关注
     * 0.1g~1g，这个量本身就是加速度通道的判据。 */
    snprintf(line, sizeof(line), "加速度 %u mg", (unsigned)tel->vibration);
    bhm_oled_pad_line(line, sizeof(line));
    ssd1306_show_mix(0, 2, line);

    /* SW-420 常态输出低，受振时输出高。和第 0 行分开：总体档位被倾角或
     * 加速度顶起来时，这一行照样能看出振动开关正不正常。 */
    snprintf(line, sizeof(line), "振动 %s", (tel->flags & BHM_FLAG_VIB) ? "有振动" : "无振动");
    bhm_oled_pad_line(line, sizeof(line));
    ssd1306_show_mix(0, 3, line);
}
#elif BHM_HW_NUM == 2
/*
 * 裂缝节点 OLED 本地台账。全中文，字库只有 16x16 一种汉字字号，
 * 一行恒 16 像素、屏幕 64 像素高只放得下 4 行。
 *
 * K230D 改成独立运行、不再接节点2之后，裂缝宽度只剩 VL53L1X 一条来源，
 * 所以第 1 行直接显 ToF 距离；原来第 3 行的 K230D 链路状态会恒为"断开"，
 * 看着像故障，改显 ToF 的信号率——距离读到 0 时光路通不通全看这个数。
 *
 * 四行分两类：第 0 行是告警档位和责任通道（本地声光预警的一部分），
 * 1~3 行是原始测量值——ToF 距离、SW-420 振动开关状态、ToF 信号率。
 * 距离是这次要盯的量，单独占一行，不跟别的挤。
 */
static const char *bhm_alarm_ch_cn(int ch)
{
    switch (ch) {
        case BHM_CH_CRACK_A:
        case BHM_CH_CRACK_B:
            /* 两个都是裂缝：K230D 独立运行之后实际报警的是 CRACK_B（ToF），
               但 CRACK_A 留着一起映射，万一 K230D 又接回来屏上不会蹦英文。 */
            return "裂缝";
        case BHM_CH_VIB:
            return "振动";
        default:
            /* 节点2 只可能报上面两种，其余是编译期就关掉的通道，落到英文名兜底 */
            return bhm_alarm_ch_name(ch);
    }
}

static void bhm_oled_update(const bhm_telemetry_t *tel, const bhm_alarm_result_t *res)
{
    char line[24];

    /* 屏不在位就彻底不碰 I2C，否则驱动每秒几十条失败 printf 会把主循环堵死 */
    if (!g_oled_on) {
        return;
    }

    /* 告警行给出档位和责任通道，现场不用猜"现在到底算不算报警、因为什么" */
    if (res->level == 0) {
        snprintf(line, sizeof(line), "正常");
    } else {
        snprintf(line, sizeof(line), "告警 L%d %s", (int)res->level, bhm_alarm_ch_cn(res->ch));
    }
    bhm_oled_pad_line(line, sizeof(line));
    ssd1306_show_mix(0, 0, line);

    /*
     * 裂缝宽度现在只有 VL53L1X 一个来源（K230D 已独立运行）。
     * crack_width2 单位 0.01mm，屏上按 mm 显示到小数一位。
     *
     * g_vl_last_status 是翻译后的用户状态：0 = 有效（含 0mm，缝闭合时就是 0），
     * 255 = 无定义/从机不在，其余是测量失败。有效才报数，无效时报状态码——
     * 别把 0mm 显示成"读数无效"，缝闭合是正常状态不是故障。
     */
    if (g_vl_last_status == 0) {
        snprintf(line, sizeof(line), "裂缝 %u.%umm",
                 tel->crack_width2 / 100, (tel->crack_width2 / 10) % 10);
    } else {
        snprintf(line, sizeof(line), "裂缝无效 st%u", (unsigned)g_vl_last_status);
    }
    bhm_oled_pad_line(line, sizeof(line));
    ssd1306_show_mix(0, 1, line);

    /* SW-420 常态输出低，振动时输出高。和第 0 行分开：总体档位被裂缝顶起来时，
     * 这一行照样能看出振动开关正不正常。 */
    snprintf(line, sizeof(line), "振动 %s", (tel->flags & BHM_FLAG_VIB) ? "有振动" : "无振动");
    bhm_oled_pad_line(line, sizeof(line));
    ssd1306_show_mix(0, 2, line);

    /*
     * K230D 链路状态那一行现在是死的——摄像头改成独立运行、不接节点2，
     * link 恒为 0，屏上会永远显示"断开"，看着像出了故障。
     * 改显 ToF 的峰值信号率：距离读到 0 时，这个数直接分开"光路不通"
     * （信号接近 0）和"目标太近/低于量程"（信号正常），是这条缝上
     * 唯一还有判断价值的量。
     */
    snprintf(line, sizeof(line), "ToF 信号%ukcps", (unsigned)g_vl_last_sig);
    bhm_oled_pad_line(line, sizeof(line));
    ssd1306_show_mix(0, 3, line);
}
#elif BHM_HW_NUM == 3
/*
 * OLED 本地台账。全中文，字库只有 16x16 一种汉字字号，所以一行恒 16 像素、
 * 屏幕 64 像素高只放得下 4 行。
 *
 * 四行装四个量：告警状态、温度、湿度+烟雾、网关链路。
 * 温度和湿度各只占半行（"25.3C" / "55%"），右边分给烟雾；
 * 第 3 行整行给网关链路状态——现场判断"数据到底有没有上云"就看这一行。
 *
 * 原来第 3 行放的是倾角、第 1 行右边放的是振动。2026-11-06 删掉：环境节点没有
 * MPU6050 也没有 SW-420，那两行永远是 "振动 无" / "倾角 0.0/0.0"，看着像传感器
 * 坏了，其实是根本没接。换成链路状态起码能一眼看出节点掉没掉线。
 *
 * 再往前那一版第 3 行放的是 MQ-2 的 AOUT 毫伏数和 GL5516 的毫伏数——那是我调试
 * 用的量，看屏的人没法从 "1200mV" 判断有没有烟。人体红外和光照不在赛题要求里。
 */
static const char *bhm_alarm_ch_cn(int ch)
{
    switch (ch) {
        case BHM_CH_TEMP:
            return "温度";
        case BHM_CH_HUMI:
            return "湿度";
        case BHM_CH_SMOKE:
            return "烟雾";
        default:
            /* 节点3 只可能报上面几种，其余是编译期就关掉的通道，落到英文名兜底 */
            return bhm_alarm_ch_name(ch);
    }
}

static void bhm_oled_update(const bhm_telemetry_t *tel, const bhm_alarm_result_t *res)
{
    char line[24];
    int t = tel->temperature;
    int td = t / 100;
    int tf = t % 100;

    /* 屏不在位就彻底不碰 I2C，否则驱动每秒几十条失败 printf 会把主循环堵死 */
    if (!g_oled_on) {
        return;
    }
    if (tf < 0) {
        tf = -tf;
    }

    /* 告警行给出档位和责任通道，现场不用猜"现在到底算不算报警、因为什么" */
    if (res->level == 0) {
        snprintf(line, sizeof(line), "正常");
    } else {
        snprintf(line, sizeof(line), "告警 L%d %s", (int)res->level, bhm_alarm_ch_cn(res->ch));
    }
    bhm_oled_pad_line(line, sizeof(line));
    ssd1306_show_mix(0, 0, line);

    /* 温度整行。只显示到 0.1 度——0.01 度对看屏的人没有意义，
     * 而 24 字节的行缓冲也放不下 "温度 25.32C 烟雾 无烟"。 */
    snprintf(line, sizeof(line), "温度 %d.%dC", td, tf / 10);
    bhm_oled_pad_line(line, sizeof(line));
    ssd1306_show_mix(0, 1, line);

    /* 湿度和烟雾挤一行，同理湿度只到 0.1% */
    snprintf(line, sizeof(line), "湿度 %u.%u%% 烟雾 %s", tel->humidity / 100,
             (tel->humidity / 10) % 10, (tel->flags & BHM_FLAG_SMOKE) ? "有烟" : "无烟");
    bhm_oled_pad_line(line, sizeof(line));
    ssd1306_show_mix(0, 2, line);

    /* 网关链路。g_ready 是"已连上并注册成功"，这一行掉线就变"离线"，
     * 和数据上不上云是同一件事，不用再去翻串口。 */
    snprintf(line, sizeof(line), "节点3 环境 %s", g_ready ? "在线" : "离线");
    bhm_oled_pad_line(line, sizeof(line));
    ssd1306_show_mix(0, 3, line);
}
#endif /* 内层：HW1/HW2/HW3 三份 OLED 实现选一份，三种形态都有屏 */

/*
 * 本地读数缓存。主循环按 BHM_LOCAL_PERIOD_MS 刷新，OLED 和遥测帧都取这一份，
 * 两边永远显示同一个值——现场"屏上写的和网关上收到的对不上"这种扯皮就没了。
 * 刷完必须整块清零再填：bhm_read_sensors 对 flags 只做 |=，不清零，
 * 复用同一块内存会让上一轮的 PIR/SMOKE 一直粘住。
 */
static bhm_telemetry_t g_local = {0};

/*
 * 本地阈值告警状态与最近一次判定结果。g_alarm_res.level 是蜂鸣器节奏的唯一输入，
 * 每 200ms 的 bhm_buzzer_alarm_poll 和每 1s 的判定之间靠它传递，不需要加锁——
 * 都是单个字，且只有主循环一个线程写。
 */
static bhm_alarm_state_t g_alarm_st;
static bhm_alarm_result_t g_alarm_res = {0};
static uint8_t g_alarm_dbg_level; /* 只用于"档位变了才打日志"，不是告警状态本身 */

/*
 * SW-420 采振动：外部中断捕获 + 30 秒保持（2026-11-12 按需求改）。
 *
 * 为什么不再轮询：振动开关的导通窗口只有几十~几百毫秒，200ms 轮询也会漏；
 * 而需求明确要求"毫秒级瞬时冲击用外部中断捕获、降低 MCU 负担"。
 *
 * 语义（与需求逐条对应）：
 *   - 捕获到一次有效冲击：vib_flag=1，并把 30s 倒计时重置到"现在"；
 *   - 倒计时期间再来新冲击：继续往后推 30s，vib_flag 保持 1；
 *   - 30s 内一次冲击都没有：vib_flag=0，振动告警解除；
 *   - 中断里做 10ms 防抖闭锁：机械抖动/电磁噪声的重复边沿直接丢掉。
 *   - vib_flag 的含义是"近 30 秒内出现过有效冲击"，不是"此刻正在振动"。
 *
 * 节点3 没有这颗开关，整段连带两个调用点一起编译掉（GPIO_13 在上面是悬空脚，
 * 读回来全看噪声，置了 BHM_FLAG_VIB 就是无中生有的振动告警）。
 */
#if BHM_HW_NUM != 3
#define BHM_VIB_HOLD_MS      30000u  /* 上传的 0/1 数据保持时长 */
#define BHM_VIB_PULSE_MS     1000u   /* 蜂鸣器用：冲击后保持"活跃"的时长 */
#define BHM_VIB_DEBOUNCE_MS  10u     /* 中断防抖闭锁窗口 */

static volatile uint32_t g_vib_last_j;   /* 最近一次"有效冲击"的时刻（30s 保持） */
static volatile uint32_t g_vib_pulse_j;  /* 同上，但只保持 1s，专供告警/蜂鸣器 */
static uint8_t g_vib_isr_ok;

/* 上升沿中断（SW-420 常态低、受振拉高）。中断上下文只做时间戳，别的不碰。 */
static void bhm_vib_isr(pin_t pin, uintptr_t param)
{
    unused(pin);
    unused(param);

    uint32_t now = osal_get_jiffies();
    /* 无符号相减，jiffies 回卷也正确 */
    if ((now - g_vib_last_j) < BHM_VIB_DEBOUNCE_MS) {
        return;
    }
    g_vib_last_j = now;
    g_vib_pulse_j = now;   /* 蜂鸣器用的短脉冲也一起刷新 */
}

/* 开机把中断挂上。失败了退回轮询（见 bhm_vib_poll 里的兜底），不影响功能。 */
static void bhm_vib_isr_init(void)
{
    errcode_t m = uapi_gpio_set_isr_mode(BHM_VIB_PIN, 1); /* 1 = 上升沿 */
    errcode_t r = uapi_gpio_register_isr_func(BHM_VIB_PIN, 1, bhm_vib_isr);
    g_vib_isr_ok = ((m == ERRCODE_SUCC) && (r == ERRCODE_SUCC)) ? 1 : 0;
    printf("[bhm] vib irq gpio%d mode:0x%x reg:0x%x -> %s\r\n",
           BHM_VIB_PIN, m, r, g_vib_isr_ok ? "interrupt" : "poll fallback");
}

/*
 * 每拍调用，把 vib_flag 写进遥测 flags。
 * 中断路径：flag = (now - 最近冲击) < 30s。
 * 兜底路径（中断注册失败）：仍按电平采样，只要读到高就当作一次冲击。
 */
static void bhm_vib_poll(bhm_telemetry_t *tel)
{
    if (!g_vib_isr_ok) {
        if (uapi_gpio_get_val(BHM_VIB_PIN) == GPIO_LEVEL_HIGH) {
            g_vib_last_j = osal_get_jiffies();
        }
    }
    if ((osal_get_jiffies() - g_vib_last_j) < osal_msecs_to_jiffies(BHM_VIB_HOLD_MS)) {
        tel->flags |= BHM_FLAG_VIB;
    } else {
        tel->flags &= (uint8_t)~(uint8_t)BHM_FLAG_VIB;
    }
}
#endif

/*
 * 遥测帧每 BHM_TELEMETRY_PERIOD_MS(2s) 发一帧，值不变的时候整行刷屏只会把
 * 真正有用的日志（注册、掉线、告警升档、I2C 失败）冲掉。改成"变了才打 +
 * 定期心跳"：静置时一分钟一条证明节点还活着，读数一跳立刻就能看到。
 * seq/node_id 必须排除在比较之外——seq 每帧都变，比了等于每帧都打。
 */
#define BHM_TEL_LOG_PERIOD_FRAMES 30 /* 30 帧 x 2s = 60s 一条心跳 */

static int bhm_send_telemetry(uint8_t seq)
{
    bhm_telemetry_t tel = g_local;
    tel.node_id = BHM_NODE_ID;
    tel.seq = seq;

    int ret = bhm_send_frame(BHM_MSG_TELEMETRY, (const uint8_t *)&tel, sizeof(tel));
    if (ret == ERRCODE_SUCC) {
        static bhm_telemetry_t last;
        static uint8_t last_valid;
        static uint16_t quiet;

        bhm_telemetry_t cur = tel;
        cur.seq = 0;
        cur.node_id = 0;

        quiet++;
        if (!last_valid || memcmp(&cur, &last, sizeof(cur)) != 0 ||
            (quiet % BHM_TEL_LOG_PERIOD_FRAMES) == 0) {
            last = cur;
            last_valid = 1;
            printf("[bhm] tel seq:%d pitch:%d roll:%d vib:%u crack:%u crack2:%u temp:%d hum:%u light:%u flags:%02x\n",
                   tel.seq, tel.tilt_pitch, tel.tilt_roll, tel.vibration, tel.crack_width,
                   tel.crack_width2, tel.temperature, tel.humidity, tel.light, tel.flags);
        }
    }
    return ret;
}

void bhm_node_on_frame(uint8_t type, const uint8_t *payload, uint16_t len)
{
    switch (type) {
        case BHM_MSG_CMD: {
            if (len < sizeof(bhm_cmd_t)) {
                printf("[bhm] cmd frame too short:%d\n", len);
                return;
            }
            bhm_cmd_t cmd;
            if (memcpy_s(&cmd, sizeof(cmd), payload, sizeof(cmd)) != EOK) {
                return;
            }
            /*
             * 命令里只有 SET_BASELINE 一条落地过，而裂缝算法已经改成"原始读数即缝宽"，
             * 不再有基准可标——收到它只回一句说明，不当成未知命令报错。
             * SET_PERIOD 要把三个函数内的 uint32_t 周期变量提到文件作用域，
             * SET_THRESHOLD 的单个 uint16_t param 表达不了"哪个通道+哪一档+什么值"，
             * 都要扩载荷，留到以后——阈值保持编译期定死，现场靠改门限电位器调。
             */
            if (cmd.cmd == BHM_CMD_SET_BASELINE) {
#if BHM_HW_NUM == 2
                printf("[bhm] crack width is raw range now, baseline nop\r\n");
#else
                printf("[bhm] no crack sensor on this node, baseline nop\r\n");
#endif
                return;
            }
            printf("[bhm] cmd target:%d cmd:%02x param:%u\n", cmd.target_node, cmd.cmd, cmd.param);
            return;
        }
        default:
            printf("[bhm] downlink type:%02x len:%d\n", type, len);
            return;
    }
}

void bhm_node_start_seek(void)
{
    sle_seek_param_t param = {0};
    param.own_addr_type = 0;
    param.filter_duplicates = 0;
    param.seek_filter_policy = 0;
    param.seek_phys = 1;
    param.seek_type[0] = 1;
    param.seek_interval[0] = BHM_SEEK_INTERVAL_DEFAULT;
    param.seek_window[0] = BHM_SEEK_WINDOW_DEFAULT;

    if (sle_set_seek_param(&param) != ERRCODE_SUCC) {
        printf("[%s] set seek param fail\n", __FUNCTION__);
        return;
    }
    if (sle_start_seek() != ERRCODE_SUCC) {
        printf("[%s] start seek fail\n", __FUNCTION__);
    }
}

#if BHM_I2C_SCAN
/*
 * I2C 地址扫描，诊断用。只扫 bus1：I2C0 的 SCL/SDA 是 GPIO_18/17，
 * 和日志口 UART0 共用同一对焊盘，拿它发时序会把串口日志搞死，所以不碰。
 *
 * 探测方式是往该地址写 1 个字节：send_len 为 0 会被 i2c_write_pre_check 拒掉
 * （ERRCODE_I2C_SEND_PARAM_INVALID），必须至少送 1 字节才有一次完整总线事务。
 * NACK 由 hal_i2c_v150 轮询中断状态发现，最坏等 CONFIG_I2C_WAIT_CONDITION_TIMEOUT=3000us，
 * 112 个地址扫一遍不到 0.4s。
 *
 * 副作用：往在线的设备写了个 0x00，诊断完记得烧回正常固件。
 */
static const struct {
    uint8_t addr;
    const char *name;
} g_i2c_known[] = {
    {0x1E, "AP3216C (not in this kit)"},
    {0x38, "AHT20"},
    {0x3C, "SSD1306"},
    {0x40, "SHT20 (not in this kit)"},
    {0x50, "JY901P"},
    {0x68, "MPU-6050"},
};

static const char *bhm_i2c_known_name(uint8_t addr)
{
    for (uint32_t i = 0; i < sizeof(g_i2c_known) / sizeof(g_i2c_known[0]); i++) {
        if (g_i2c_known[i].addr == addr) {
            return g_i2c_known[i].name;
        }
    }
    return "";
}

static int bhm_i2c_probe(uint8_t addr)
{
    uint8_t byte = 0;
    i2c_data_t data = {0};
    data.send_buf = &byte;
    data.send_len = 1;
    return uapi_i2c_master_write(BHM_I2C_BUS, addr, &data) == ERRCODE_SUCC;
}

static void bhm_i2c_scan_once(void)
{
    int found = 0;
    printf("[scan] --- bus%d probe 0x08..0x77 ---\n", BHM_I2C_BUS);
    for (uint16_t a = 0x08; a <= 0x77; a++) {
        if (bhm_i2c_probe((uint8_t)a)) {
            printf("[scan] ACK 0x%02X  %s\n", a, bhm_i2c_known_name((uint8_t)a));
            found++;
        }
    }
    printf("[scan] --- done, %d device(s) ---\n", found);
}

static void bhm_i2c_scan_loop(void)
{
    /* 固定 100k：扫描是通用探测，跟业务用的速率无关 */
    uapi_pin_set_mode(BHM_I2C_SCL_PIN, BHM_I2C_PIN_MODE);
    uapi_pin_set_mode(BHM_I2C_SDA_PIN, BHM_I2C_PIN_MODE);
    uapi_pin_set_pull(BHM_I2C_SCL_PIN, PIN_PULL_TYPE_UP);
    uapi_pin_set_pull(BHM_I2C_SDA_PIN, PIN_PULL_TYPE_UP);

    uint32_t r = uapi_i2c_master_init(BHM_I2C_BUS, 100000, 0);
    printf("[scan] i2c bus%d init:0x%x\n", BHM_I2C_BUS, r);
    if (r != ERRCODE_SUCC) {
        return;
    }
    while (1) {
        bhm_i2c_scan_once();
        osal_msleep(5000);
    }
}
#endif /* BHM_I2C_SCAN */

static void *bhm_node_task(const char *arg)
{
    unused(arg);

#if BHM_I2C_SCAN
    /*
     * 诊断模式：SLE 那套整个跳过，只扫 I2C1。
     * 这里用提前 return 而不是 #if 把下面的代码编掉——编掉会让一堆 static
     * 函数/变量变成 unused，而工程是 -Werror，直接构建失败。
     */
    bhm_i2c_scan_loop();
    return NULL;
#endif
    g_sle_announce_seek_cbk.sle_enable_cb = sle_client_sle_enable_cbk;
    g_sle_announce_seek_cbk.seek_enable_cb = sle_client_seek_enable_cbk;
    g_sle_announce_seek_cbk.seek_result_cb = sle_client_seek_result_info_cbk;
    g_sle_announce_seek_cbk.seek_disable_cb = sle_client_seek_disable_cbk;
    sle_announce_seek_register_callbacks(&g_sle_announce_seek_cbk);

    g_connect_cbk.connect_state_changed_cb = sle_client_connect_state_changed_cbk;
    g_connect_cbk.pair_complete_cb = sle_sample_pair_complete_cbk;
    g_connect_cbk.connect_param_update_req_cb = sle_sample_update_req_cb;
    g_connect_cbk.connect_param_update_cb = sle_sample_update_cb;
    g_connect_cbk.read_rssi_cb = sle_sample_read_rssi_cb;
    sle_connection_register_callbacks(&g_connect_cbk);

    g_sle_ssapc_cbk.exchange_info_cb = sle_client_exchange_info_cb;
    g_sle_ssapc_cbk.find_structure_cb = sle_client_find_structure_cb;
    g_sle_ssapc_cbk.ssapc_find_property_cbk = sle_client_find_property_cb;
    g_sle_ssapc_cbk.find_structure_cmp_cb = sle_client_find_structure_cmp_cb;
    g_sle_ssapc_cbk.write_cfm_cb = sle_client_write_cfm_cb;
    g_sle_ssapc_cbk.read_cfm_cb = sle_client_read_cfm_cb;
    g_sle_ssapc_cbk.notification_cb = sle_notification_cb;
    g_sle_ssapc_cbk.indication_cb = sle_indication_cb;
    ssapc_register_callbacks(&g_sle_ssapc_cbk);

    if (enable_sle() != ERRCODE_SUCC) {
        printf("[%s] enable sle failed\n", __FUNCTION__);
        return NULL;
    }

    sle_addr_t local = {0};
    (void)memcpy_s(local.addr, SLE_ADDR_LEN, local_addr, SLE_ADDR_LEN);
    local.type = 0;
    (void)sle_set_local_addr(&local);
    (void)sle_set_local_name((const uint8_t *)BHM_NODE_NAME, strlen(BHM_NODE_NAME));

    printf("[bhm] node up, id:%d, looking for %s\n", BHM_NODE_ID, BHM_GW_NAME);
    bhm_sensors_init();
    bhm_buzzer_selftest();
    /*
     * 灯也自检一下：闪两下再灭。蜂鸣器能听、灯能看，烧完固件不用等告警
     * 就能确认 GPIO_10 这颗脚配对了、灯珠没焊反。只在启动时阻塞这 400ms。
     */
    bhm_alarm_led_selftest();
    bhm_node_start_seek();
    bhm_alarm_state_init(&g_alarm_st);

    uint32_t tel_period = osal_msecs_to_jiffies(BHM_TELEMETRY_PERIOD_MS);
    uint32_t hb_period = osal_msecs_to_jiffies(BHM_HEARTBEAT_PERIOD_MS);
    uint32_t local_period = osal_msecs_to_jiffies(BHM_LOCAL_PERIOD_MS);
    uint32_t last_tel = 0;
    uint32_t last_hb = 0;
    uint32_t last_local = 0;
    uint8_t seq = 0;

    while (1) {
        uint32_t now = osal_get_jiffies();

        bhm_buzzer_poll();
        bhm_buzzer_alarm_poll(g_alarm_res.level);
        /* 告警灯与蜂鸣器同一个节拍、同一份档位，二者不会各说各话 */
        bhm_alarm_led_poll(g_alarm_res.level);

        /* 节点2：把 K230D 送来的字节从接收环里解析成帧。中断回调只搬字节，
         * 解析和回执必须放主循环（uapi_uart_write 在中断上下文里有锁重入风险）。
         * 每 200ms 一拍，K230D 每 200ms 发一帧，正好不积压。 */
#if BHM_HW_NUM == 2
        k230d_uart_poll();
#endif

        /*
         * 本地读数和刷屏不挂 g_ready：网关没连上、还没注册、甚至刚烧完固件，
         * OLED 都得自己在转，告警蜂鸣也不能跟着哑掉——网关掉线时本地声光预警
         * 反而更重要。
         */
#if BHM_HW_NUM != 3
        bhm_vib_poll(&g_local);
#endif

        if ((now - last_local) >= local_period) {
            last_local = now;
            (void)memset_s(&g_local, sizeof(g_local), 0, sizeof(g_local));
            g_local.node_id = BHM_NODE_ID;
            bhm_read_sensors(&g_local);
#if BHM_HW_NUM != 3
            /* I2C 拉不起来时 bhm_read_sensors 会提前 return，SW-420 是纯 GPIO、
             * 不依赖总线，所以这里再读一次兜底，振动通道不跟着传感器一起哑掉。 */
            bhm_vib_poll(&g_local);
#endif
            /* 三种形态都有屏。HW1 的 bhm_oled_update 自己判 g_oled_on，
             * 座上没插屏时直接返回，不会去碰 I2C。 */
            bhm_oled_update(&g_local, &g_alarm_res);
        }

        /*
         * 阈值判定。纯计算、不碰硬件，跑在 SLE 回调之外的主循环里。
         * 每 200ms 一拍而不是每 1s：脉冲式 SW-420 靠节拍粒度攒活跃时长，
         * 采样太粗会连导通窗口一起漏掉。模拟量通道的去抖是按毫秒算的
         * (BHM_ALARM_DEBOUNCE_MS)，加密采样不改变"连续 2s 超阈才升档"的语义，
         * 只是判定点更密、蜂鸣器换档更及时。网关侧仍按遥测周期(2s)判一次，
         * FSM 内部按毫秒累计，两边升档时刻落在同一根时间轴上。
         * cal 传 NULL：裂缝宽度已经是原始读数，没有基准要建，闸门只看
         * 遥测里的 BHM_FLAG_CRACK_VALID。
         */
        /*
         * 蜂鸣器只跟"刚刚发生的冲击"走，不跟上传那个 30 秒保持标志走。
         * 需求原文："上传的数据保持 30 秒，不是响 30 秒"——所以喂给 FSM 的
         * 用 1 秒短脉冲，g_local 里给云端的 BHM_FLAG_VIB 仍然是 30 秒。
         */
        bhm_telemetry_t ev = g_local;
#if BHM_HW_NUM != 3
        if ((osal_get_jiffies() - g_vib_pulse_j) < osal_msecs_to_jiffies(BHM_VIB_PULSE_MS)) {
            ev.flags |= BHM_FLAG_VIB;
        } else {
            ev.flags &= (uint8_t)~(uint8_t)BHM_FLAG_VIB;
        }
#endif
        bhm_alarm_eval(BHM_HW_NUM, &ev, BHM_LOOP_PERIOD_MS, &g_alarm_st,
                       NULL, &g_alarm_res);
        /*
         * 本地告警串口也别依赖网关。上面那条 tel printf 在 bhm_send_telemetry 里，
         * 只有 g_ready 才打；网关不在电时串口全程安静，光听蜂鸣器根本分不出是
         * 温度、湿度还是烟雾在告。只在档位变化时打一条，不然 1 秒一条把日志刷满。
         */
        if (g_alarm_res.level != g_alarm_dbg_level) {
            g_alarm_dbg_level = g_alarm_res.level;
            printf("[bhm] local alarm level:%d ch:%s value:%d pitch:%d roll:%d acc:%u temp:%d hum:%u\r\n",
                   (int)g_alarm_res.level,
                   (g_alarm_res.ch >= 0) ? bhm_alarm_ch_name(g_alarm_res.ch) : "-",
                   (int)g_alarm_res.value, (int)g_local.tilt_pitch,
                   (int)g_local.tilt_roll, (unsigned)g_local.vibration,
                   (int)g_local.temperature, (unsigned)g_local.humidity);
        }
        if (g_alarm_res.level > 0) {
            g_local.flags |= BHM_FLAG_ALARM;
        }
        if (bhm_buzzer_active()) {
            g_local.flags |= BHM_FLAG_BUZZER;
        }

        if (g_ready) {
            if (!g_registered) {
                /* 注册帧必须第一个到，网关据此分配节点表槽位 */
                if (bhm_send_register() == ERRCODE_SUCC) {
                    g_registered = 1;
                    last_tel = now;
                    last_hb = now;
                }
            } else {
                if ((now - last_tel) >= tel_period) {
                    if (bhm_send_telemetry(seq++) == ERRCODE_SUCC) {
                        last_tel = now;
                    }
                } else if ((now - last_hb) >= hb_period) {
                    if (bhm_send_heartbeat() == ERRCODE_SUCC) {
                        last_hb = now;
                    }
                }
            }
        }

        osal_msleep(BHM_LOOP_PERIOD_MS);
    }
    return NULL;
}

static void bhm_node_entry(void)
{
    osal_task *task_handle = NULL;
    osal_kthread_lock();
    task_handle = osal_kthread_create((osal_kthread_handler)bhm_node_task, 0, "bhm_node_task",
                                      BHM_NODE_TASK_STACK_SIZE);
    if (task_handle != NULL) {
        (void)osal_kthread_set_priority(task_handle, BHM_NODE_TASK_PRIO);
        osal_kfree(task_handle);
    }
    osal_kthread_unlock();
}

app_run(bhm_node_entry);
