#ifndef BHM_NODE_H
#define BHM_NODE_H

#include <stdint.h>
/* BHM_HW_xxx 枚举定义在帧协议头里，本文件的身份判断要用到 */
#include "../sle_06_bhm_gateway/bhm_protocol.h"

/*
 * 本节点身份。多节点联调时每块板子必须改成不同的值，
 * 网关按 node_id 寻址、节点表也按 node_id 判重。
 *
 * build_nodes.sh 只 sed BHM_NODE_ID 一项，硬件形态跟着 node_id 走，
 * 三块板子的分工就不会因为手改漏而串味。
 */
#define BHM_NODE_ID 1

/*
 * 硬件形态编号，编译期分支只用它。
 * 踩过的坑：预处理器的 #if 看不见枚举常量（bhm_hw_type_t 里的 BHM_HW_CRACK
 * 不是宏，#if 里未定义的标识符一律当 0），所以
 *     #if BHM_NODE_HW_TYPE == BHM_HW_CRACK
 * 会变成 0 == 0 恒为真，三块板全编进裂缝分支。编译期判断必须走这套数字宏。
 */
#ifndef BHM_HW_NUM
#if BHM_NODE_ID == 1
#define BHM_HW_NUM 1
#elif BHM_NODE_ID == 2
#define BHM_HW_NUM 2
#else
#define BHM_HW_NUM 3
#endif
#endif

/* 运行期形态，注册帧的 hw_type 字段用它 */
#if BHM_HW_NUM == 1
#define BHM_NODE_HW_TYPE BHM_HW_TILT_VIB   /* MPU6050 模块 + SW-420 */
#elif BHM_HW_NUM == 2
#define BHM_NODE_HW_TYPE BHM_HW_CRACK      /* K230D(UART 裂缝) + SW-420 */
#else
#define BHM_NODE_HW_TYPE BHM_HW_ENVIRON    /* AHT20 + MQ-2 + PIR + GL5516 */
#endif
#define BHM_NODE_FW_VER 0x01

/*
 * I2C 诊断扫描开关。置 1 时固件退化成纯扫描器：不使能 SLE、不读业务传感器，
 * 只把 I2C1 总线上所有应答的地址打出来，每 5 秒重扫一次（方便一边焊一边看）。
 * 用来回答"某个传感器到底在不在线、认到哪个地址"，比一块块板猜快。
 * 正常固件必须是 0；build_scan.sh 用 sed 临时改成 1，编完立刻改回 0。
 */
#ifndef BHM_I2C_SCAN
#define BHM_I2C_SCAN 0
#endif

/* 目标网关名，与 bhm_gateway.h 里的 BHM_GATEWAY_NAME 保持一致 */
#define BHM_GW_NAME "BHM-GW"

/* 本机广播名，仅用于抓包时区分板子，链路本身不依赖它 */
#define BHM_STR_(x) #x
#define BHM_STR(x) BHM_STR_(x)
#define BHM_NODE_NAME "BHM-N" BHM_STR(BHM_NODE_ID)

/*
 * 板载蜂鸣器：GPIO_3，pin mode 1 = PWM，PWM 通道 3。三块板子都是这一个脚。
 * 依据：SDK 自带例程 demo/001_buzzer（CONFIG_PWM_PIN 3 / CONFIG_PWM_PIN_MODE 1 /
 * PWM_CHANNEL 3），以及 EXB 板原理图 J3 第 4 针网名 BUZ_PWM_M——"与板载蜂鸣器共用"。
 * HOME 板 J1 第 4 针同样是 IO3，所以 HOME/EXB 两块板子的板载蜂鸣器是同一个脚。
 *
 * 网名带 PWM 说明它是无源压电片：GPIO 直拉高只会"嗒"一声，必须送方波才响。
 * 之前给节点1/2 各外接一个蜂鸣器模块（GPIO_13 / GPIO_10）的方案作废，
 * 顺带解掉了节点1 蜂鸣器与 SW-420 抢 GPIO_13 的问题——GPIO_13 现在整个留给振动开关。
 *
 * 引脚、波形、告警节奏全部定义在共用的 bhm_buzzer.h 里，节点和网关编同一份，
 * 现场听起来是一个节奏。驱动本身也在共用的 bhm_buzzer.c。
 */
#include "../sle_06_bhm_gateway/bhm_buzzer.h"

/*
 * 告警指示灯 = EXB 板上的 LED1，数据脚 GPIO_10。
 *
 * **2026-11-09 更正：LED1 是 WS2812B-V5 全彩灯珠，不是普通 LED。**
 * 原理图 EXB 页 LED1 位号下的器件型号就是 WS2812B-V5/W，四脚
 * VDD/DO/GND/DIN，DO 悬空。数据链：HI3863 IO10 → J3-8/J4-8 →
 * 网 LED_PWM_M → J8-2 →[J8 跳线 2-3]→ 网 LED_PWM → J5-2
 * →[J5 跳线 2-1]→ 网 LED_ID_1 → R8(100Ω) → LED1.DIN。
 *
 * 之前这里写"SDK 例程 base_01_ledblink 用 GPIO_10 点灯、普通 GPIO 拉高就亮"
 * 是错的：那个例程用的是 **GPIO_13**，而且 GPIO_13 在本项目里已被 SW-420
 * 占着。WS2812B 必须按 800kHz 单总线时序送 24 位 GRB 才亮，
 * 静态电平它一个字节都不收——2026-11-06 那版上板不亮就是这个原因。
 * 驱动见 ../sle_06_bhm_gateway/bhm_ws2812.{h,c}。
 *
 * 另外板上两颗三针跳线帽（PZ254V-11-03P）必须短接：
 *   J8 的 2-3（标"RGB灯开关"）、J5 的 1-2（标"RGB灯-灯带切换"）。
 * 少一个数据线就到不了板载灯珠，固件再对也不亮。
 *
 * 三块节点板都有 EXB 板，所以这个脚三块都够得着（不是只有节点3）。
 * GPIO_13 是 SW-420、GPIO_3 是蜂鸣器 PWM，都没冲突。
 *
 * 想关掉就把这里改成 0xFF，bhm_alarm_led_init/poll 会整体退化成空操作。
 */
#ifndef BHM_ALARM_LED_PIN
#define BHM_ALARM_LED_PIN 10
#endif

/*
 * 振动开关 SW-420 的数字输出，GPIO_13。节点1（倾斜）和节点2（裂缝）各一颗，
 * 都落在 EXB 板 J3 第 5 针。常态输出低，受振时输出高。
 * 这个脚以前被节点1 的外接蜂鸣器占着，现在蜂鸣器统一改走板载 PWM3，冲突解除。
 *
 * 节点3（环境）没有这颗开关，2026-11-06 把 HW3 分支里读它的代码整个删了。
 * 悬空脚读回来是高是低全看板上噪声，留着就是无中生有的振动告警。
 *
 * 上电必须三件套齐全：uapi_pin_set_mode(PIN_MODE_0) + uapi_pin_set_pull(UP) +
 * uapi_gpio_set_dir(INPUT)。WS63 的 set_dir 只设方向、不碰引脚复用，
 * 少了 set_mode 的话脚可能留在别的功能上，set_dir 照样返回 0 但电平读不回来
 * （2026-11-05 节点2 实测：整个房子模型拿起来都没反应，就是缺了这一笔）。
 */
#ifndef BHM_VIB_PIN
#define BHM_VIB_PIN 13
#endif

/*
 * 倾角去皮（节点1 专用）。模块是粘在房屋模型顶上的，粘的角度不可能正好水平，
 * 桌面和房屋底座本身也不水平。绝对倾角把这三项误差一起吃进去：2026-11-06 实测
 * 房屋水平摆放时稳定读 0.9°，正好落在倾角通道 L1 的滞环死区（释放 0.4°、触发
 * 1.0°）里，FSM 既不升也降不了，永久锁档，蜂鸣器响个不停。
 *
 * 所以上电后把"房屋水平摆放"这个姿态记成零倾斜基准，之后 pitch 就是相对基准转了
 * 多少度。判据是连续 BHM_TARE_STABLE_N 次读数的去重力幅值都不超过
 * BHM_TARE_STABLE_MG——模块被安静地放着才算数，在手上接电不会把错误姿态焊成
 * 基准。参考姿态恒读 0.00°，蜂鸣器不响；阈值才是真正的"结构倾斜量"。
 *
 * 想重新去皮只能断电重来：协议帧冻结在 19 字节，没有富余字段传基准，节点侧也
 * 没有可用的触发源（BHM_CMD_SET_BASELINE 没有调用方，见 bhm_gateway.c）。
 */
#ifndef BHM_TARE_STABLE_N
#define BHM_TARE_STABLE_N 5      /* 本函数 1 秒一拍，5 次 = 上电后约 5 秒 */
#endif

#ifndef BHM_TARE_STABLE_MG
#define BHM_TARE_STABLE_MG 150   /* 实测参考姿态 28~41mg，取 3 倍余量 */
#endif

/*
 * 节点2（裂缝）专用引脚。2026-11-06 起裂缝测量路线：
 *   K230D 独立运行、不接节点2；节点2 侧只剩 VL53L1X 一颗 ToF 出距离。
 *
 * 现在的 J3 占用：
 *   J3-1/J3-2 = SCL/SDA -> VL53L1X(0x29) 和 SSD1306 OLED(0x3C) 并挂同一条 I2C1
 *   J3-5      = IO13   -> SW-420 振动开关 DO
 *   J3-4      = IO3    -> 板载蜂鸣器 BUZ_PWM_M（见上面的 BHM_BUZZER_PIN）
 *   J3-10     = GND    -> 传感器和 K230D（若接）的地都接这里
 *   J3-11     = 3V3    -> 传感器电源
 *
 * VL53L1X 只挂一颗，**XSHUT 不接**：走 vl53l1x_init_one(0x29) 单颗入口，
 * 用出厂默认地址，不需要 XSHUT 编址。所以 J3-6(IO12) / J3-7(IO11) 空着不用
 * ——那两个脚是早年两颗 VL53L1X 靠 XSHUT 轮流放开编址时用的，现在没有第二颗。
 *
 * K230D 的串口走 UART2，不占 J3：TX=GPIO_7/RX=GPIO_8 在端口A 上
 * （针9/针10，针9 要把 J7 跳线帽从 2-3 改到 1-2）。K230D 那头是它板上唯一的
 * PH 座（PH_1x04_P2.00mm，GPIO40/41 在里面，没有 GND 脚、针序要上板量）。
 * 接线见 hal_bsp_k230d_uart.h 和 _排查记录/K230D接节点2-引脚与通信.md。
 * 注：2026-11-06 起 K230D 不再接节点2，这条链路固件里仍初始化但不收数据。
 * J3-9 = IO9 官方引脚表存疑，本节点不用它。
 */

/*
 * 节点3（环境）专用引脚。硬件形态 = EXB 板（MCU 在这块）+ HOME 板叠在上面，
 * 中间用排针对插：HOME 的 J1(12P 母) 对 EXB 的 J3(12P 公)，12 针一一对应。
 * 对插后不用飞线就能拿到的是：
 *   J3-2/J3-1 = SDA/SCL -> AHT20(0x38)、SSD1306(0x3C)，都在 EXB 板上
 *   J3-3      = IO14   -> HOME 板 PIR 人体红外
 *   J3-6      = IO12   -> HOME 板 GL5516 光敏电阻（PD_ADC）
 *   J3-4      = IO3    -> 板载蜂鸣器 BUZ_PWM_M
 *   J3-8      = IO10   -> HOME 板 LED_PWM
 *   J3-5      = IO13   -> SW-420 振动开关（与 MPU6050 一起外接，见下）
 * MQ-2 在 HOME 板的 J2(10P) 上，J2 与 EXB 排针错一位不能直接插，必须飞两根线：
 *   HOME J2-8 (IO7 = MQ-2 AOUT 模拟量) -> EXB J7-1 (IO7)
 *   HOME J2-9 (IO8 = MQ-2 DOUT 数字量) -> EXB 端口A 第10针 (IO8，J1-10/J2-10 并联)
 *
 * 节点1（倾斜振动）与节点3 的 MPU6050 都是**外接模块**，不用套件里的 WEAR 扩展板
 * （2026-11-05 用户确认："都不用 WEAR 扩展板，用的是 MPU6050 模块和 SW20"）。
 * 模块的 SDA/SCL 并到 J3-2/J3-1 即可，和 AHT20/OLED 共用同一条 I2C1。
 * 模块上 AD0 一般有默认上下拉，地址不是 0x68 就是 0x69；驱动 init 时两个都试，
 * 拿 WHO_AM_I 定案，所以这里不用（也不该）把地址写死。
 */

/*
 * MQ-2 烟雾数字量。原理图：MQ-2 的 AOUT 进 LM393 反相端，10K 电位器抽头进同相端
 * 作基准，开集输出经 R1(1K)+LED 上拉到 VCC。故气体超阈 → 反相端高于基准 →
 * 输出管导通 → DOUT 被拉低、LED 亮。低电平有效。
 */
#ifndef BHM_SMOKE_PIN
#define BHM_SMOKE_PIN 8
#endif

/* MQ-2 烟雾模拟量，AOUT。WS63 的 ADC 通道与 GPIO 是同一批焊盘：CH0~CH5 = GPIO_07~12 */
#ifndef BHM_SMOKE_ADC_CH
#define BHM_SMOKE_ADC_CH 0
#endif

/* GL5516 光敏电阻分压点 PD_ADC，落在 ADC CH5 = GPIO_12 */
#ifndef BHM_LIGHT_ADC_CH
#define BHM_LIGHT_ADC_CH 5
#endif

/* HOME 板 PIR 人体红外输出，常态低，有人时拉高 */
#ifndef BHM_PIR_PIN
#define BHM_PIR_PIN 14
#endif

/*
 * ADC 单次读数的等待时间。WS63 的 ADC 只有自动扫描一条路能出数
 * （hal_adc_v154_manual_sample 直接 return 0），数据是 FIFO 水位中断推进来的，
 * 必须等至少一批采样落到 FIFO 再关通道，否则 hal_adc_fifo_data_2_voltage
 * 倒出来的还是上一个通道的残留批次。
 */
#ifndef BHM_ADC_SETTLE_MS
#define BHM_ADC_SETTLE_MS 100
#endif

/*
 * I2C1 速率。节点2 的 I2C1 上有 VL53L1X(0x29) 和 SSD1306(0x3C) 两颗，
 * 400kHz 会让整帧刷屏更快（一行 21 个汉字，一次 show_mix 几十字节），
 * VL53L1X 也支持到 400kHz 快速模式，所以保持 400k；其余节点 100k 就够。
 */
#ifndef BHM_I2C_SPEED
#if BHM_HW_NUM == 2
#define BHM_I2C_SPEED 400000
#else
#define BHM_I2C_SPEED 100000
#endif
#endif

#define BHM_NODE_TASK_PRIO 24
#define BHM_NODE_TASK_STACK_SIZE 0x2000

/* 上报节奏。网关侧离线判定是 15s，心跳取 5s 留足余量 */
#define BHM_TELEMETRY_PERIOD_MS 2000
#define BHM_HEARTBEAT_PERIOD_MS 5000
#define BHM_LOOP_PERIOD_MS 200

/*
 * 本地读数/OLED 刷新周期。必须和上报周期分开：
 * OLED 是本地台账，网关没连上时它也得自己转，所以刷新放在主循环里、不挂 g_ready；
 * 而 HW3 的 bhm_read_sensors 每通道要等 BHM_ADC_SETTLE_MS(100ms) 的 ADC 稳定，
 * 两颗模拟量合计 200ms，正好抵掉一个主循环周期——刷太快会把循环占满，
 * 蜂鸣器关断最多要晚一个周期才生效。1s 对温湿度/烟雾/光照的目视已经够用。
 */
#define BHM_LOCAL_PERIOD_MS 1000

#define BHM_MTU_SIZE_DEFAULT 256
#define BHM_SEEK_INTERVAL_DEFAULT 500
#define BHM_SEEK_WINDOW_DEFAULT 100
#define UUID_16BIT_LEN 2

/* 收到网关下行帧后的业务入口 */
void bhm_node_on_frame(uint8_t type, const uint8_t *payload, uint16_t len);

/* 连接与发现结果：回调线程写，主循环读，都是单个字故无需加锁 */
extern uint16_t g_conn_id;
extern uint16_t g_property_handle;
extern volatile uint8_t g_ready;       /* 服务与特征发现完成，可以开始发帧 */
extern volatile uint8_t g_registered;  /* 注册帧已发出 */

/* 开始/恢复扫描，掉线重连也走这里 */
void bhm_node_start_seek(void);

#endif
