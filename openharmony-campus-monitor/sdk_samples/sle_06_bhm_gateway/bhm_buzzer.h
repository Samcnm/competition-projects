#ifndef BHM_BUZZER_H
#define BHM_BUZZER_H

#include <stdint.h>
#include "bhm_alarm.h" /* BHM_ALARM_LEVEL_MAX：告警节奏按档位分档 */

/*
 * 板载蜂鸣器驱动，节点与网关共用同一份 .c。
 *
 * 为什么是共享文件而不是各写一份：蜂鸣器是本地声光预警的最后一个执行环节，
 * 节点和网关都靠它发声。分成两份，迟早出现"节点按 L2 的节奏响、网关按 L1 响"
 * 这种现场对不上账的问题；编同一个文件，参数和节奏从机制上就不可能分叉。
 * 两块板子的蜂鸣器本来就是同一个脚、同一套 PWM 参数（见《传感器引脚连接表》
 * 第八节），共用一份顺理成章。
 *
 * 蜂鸣器只有一个所有者：调用方。节点侧是 bhm_alarm_buzzer_poll，
 * 网关侧是 bhm_gw_ui。别在别的地方直接调 bhm_buzzer_beep，
 * 否则两个节奏会互相抢同一个蜂鸣器，听起来忽快忽慢。
 */

/*
 * GPIO_3，pin mode 1 = PWM，PWM 通道 3。所有板子都是这一个脚。
 * 依据：SDK 自带例程 demo/001_buzzer（CONFIG_PWM_PIN 3 / CONFIG_PWM_PIN_MODE 1 /
 * PWM_CHANNEL 3），以及 EXB 板原理图 J3 第 4 针网名 BUZ_PWM_M。
 * HOME 板 J1 第 4 针同样是 IO3，两块板子的板载蜂鸣器是同一个脚。
 *
 * 网名带 PWM 说明它是无源压电片：GPIO 直拉高只会"嗒"一声，必须送方波才响。
 */
#define BHM_BUZZER_PIN       3
#define BHM_BUZZER_PIN_MODE  1
#define BHM_BUZZER_PWM_CH    3
#define BHM_BUZZER_PWM_GROUP 3

/*
 * 波形周期。PWM 总线时钟 40MHz（pwm_porting.c 的 BUS_CLOCK_TIME_40M，
 * 例程注释里写的 32MHz 是旧的，别信）。
 * 20000 + 10000 = 30000 tick -> 750us -> 约 1333Hz，占空比 1/3，压电片在这个频段最响。
 * 约束：low+high 必须 <= 0xFFFF（pwm_port_param_check）。
 */
#define BHM_BUZZER_LOW_TICKS  20000
#define BHM_BUZZER_HIGH_TICKS 10000

#define BHM_BUZZER_ON_MS 120 /* 单次蜂鸣时长，上电自检也用这个 */

/* 上电自检连响几声，烧完固件先听这个确认接线和极性 */
#define BHM_BUZZER_SELF_TEST_CNT 3

/*
 * 告警蜂鸣节奏。档位越高响得越急，L3 基本连成一片：
 *   L1 提示 响 120ms / 停 1500ms
 *   L2 警告 响 250ms / 停 1000ms
 *   L3 严重 响 500ms / 每 250ms 重续一次，听起来是连续的
 * 节点与网关用同一组数，现场听起来是一个节奏，不会出现"网关在急、节点在慢"。
 */
#define BHM_ALARM_BUZZ_L1_MS      120
#define BHM_ALARM_BUZZ_L1_GAP_MS  1500
#define BHM_ALARM_BUZZ_L2_MS      250
#define BHM_ALARM_BUZZ_L2_GAP_MS  1000
#define BHM_ALARM_BUZZ_L3_MS      500

/*
 * 打开 PWM 通道并注册中断。整个生命周期只做一次：
 * 绝不要 open/close 反复调——close 内部会 set_action(group, STOP)，
 * 还会 osal_irq_free 掉 PWM_ABNOR/PWM_CFG 两个中断号，第二次 open 后再
 * osal_irq_request 就再也起不来了（实测自检只剩第一声）。
 */
void bhm_buzzer_init(void);

/* 起响 ms 毫秒后自动停。非阻塞，只记截止点，由 bhm_buzzer_poll 收尾。
 * 已经在响就顺延截止点，等于重新计时。 */
void bhm_buzzer_beep(uint16_t ms);

/* 主循环里反复调，到点停响。不起床睡在这里面。 */
void bhm_buzzer_poll(void);

/* 上电自检：连响 BHM_BUZZER_SELF_TEST_CNT 声。会阻塞，只能在启动时调。 */
void bhm_buzzer_selftest(void);

/* 蜂鸣器此刻是否正在响。遥测帧的 BHM_FLAG_BUZZER 用它填。 */
int bhm_buzzer_active(void);

/*
 * 告警蜂鸣节奏驱动。挂在主循环里，和 bhm_buzzer_poll 一样同一个节拍跑，
 * 自己不睡、不发 PWM，只是到点调一次 bhm_buzzer_beep。
 * level 传 0 表示解除告警，会把排程状态清掉。
 */
void bhm_buzzer_alarm_poll(uint8_t level);

#endif
