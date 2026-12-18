#ifndef BHM_ALARM_H
#define BHM_ALARM_H

#include <stdint.h>
#include "bhm_protocol.h"

/*
 * 阈值告警判定，节点与网关两端共用本文件。
 *
 * 做成一份而不是两份，是为了让"节点认为超阈、网关认为没超"这种扯皮不可能发生：
 * 同一个 FSM 编进两个工程，语义逐字节相同。模块本身只做纯计算，不碰任何硬件——
 * 蜂鸣器/OLED 归节点，MQTT 上云归网关，两边各驱动各的输出，谁也不越界。
 *
 * 判定分两类通道：
 *   模拟量（倾角/加速度/裂缝/温度/湿度）按门限比大小，带滞环；
 *   开关量（烟雾 MQ-2）按累计持续时长分档，边界抖动天然被滤掉；
 *   脉冲开关量（振动 SW-420）按累计活跃时长分档，但活跃量会衰减而不是清零。
 */

#define BHM_ALARM_LEVEL_MAX 3 /* 最高告警档位：0 正常 1 提示 2 警告 3 严重 */

typedef enum {
    BHM_CH_TILT = 0,
    BHM_CH_VIB,
    BHM_CH_ACC,
    BHM_CH_CRACK_A,
    BHM_CH_CRACK_B,
    BHM_CH_TEMP,
    BHM_CH_HUMI,
    BHM_CH_SMOKE,
    BHM_CH_NUM
} bhm_ch_t;

#define BHM_CH_KIND_ANALOG 0
#define BHM_CH_KIND_SW     1
#define BHM_CH_KIND_SW_PULSE 2 /* 脉冲式开关量：静默时活跃量衰减，不清零 */

/*
 * 去抖/清抖统一用毫秒而不是"连续 N 次"。节点本地 1s 判一次、网关 2s 收一帧，
 * 按次数算两边升档的实际耗时能差一倍；按毫秒算才在时间轴上一致。
 */
#define BHM_ALARM_DEBOUNCE_MS 2000 /* 连续超阈这么久才升一档 */
#define BHM_ALARM_CLEAR_MS    3000 /* 连续恢复到释放值这么久才降一档 */

/* 滞环：释放阈值取触发值的 4/5，读数在门限附近抖动时不会来回改档 */
#define BHM_ALARM_HYST_NUM 4
#define BHM_ALARM_HYST_DEN 5

typedef struct {
    /* 下标就是档位 0..3，0 号（正常）恒为 0 用不到：
     *   enter[L]  读数达到什么程度算第 L 档
     *   exit_[L]  读数回落到什么程度算退出第 L 档
     * 模拟量两者都是物理量（0.01 单位），开关量两者都是毫秒。 */
    int32_t  enter[BHM_ALARM_LEVEL_MAX + 1];
    int32_t  exit_[BHM_ALARM_LEVEL_MAX + 1];
    uint32_t enter_ms; /* 模拟量去抖时长，开关量不用 */
    uint32_t exit_ms;  /* 模拟量清抖时长，开关量不用 */
    uint8_t  alarm_type; /* bhm_alarm_type_t */
    uint8_t  max_level;  /* 该通道最高能升到几档，烟雾只到 L2 */
    uint8_t  kind;       /* BHM_CH_KIND_xxx */
    uint8_t  enabled;    /* 0 = 该硬件形态没有这个传感器，通道直接不生效 */
} bhm_alarm_ch_cfg_t;

/* 一种硬件形态的完整通道配置，bhm_alarm_cfg_get 按 hw_type 取 */
typedef struct {
    bhm_alarm_ch_cfg_t ch[BHM_CH_NUM];
} bhm_alarm_cfg_set_t;

typedef struct {
    uint8_t  level;
    uint32_t hi_ms; /* 连续超阈/活跃累计时长 */
    uint32_t lo_ms; /* 连续恢复/静默累计时长 */
} bhm_alarm_ch_st_t;

typedef struct {
    bhm_alarm_ch_st_t ch[BHM_CH_NUM];
    uint8_t level;   /* 上次判定的总体档位 */
    int8_t  last_ch; /* 上次判定的责任通道，-1 表示一切正常 */
} bhm_alarm_state_t;

typedef struct {
    uint8_t level;      /* 本次判定后的总体档位 */
    int8_t  ch;         /* 档位最高的通道，-1 表示一切正常 */
    int32_t value;      /* 该通道本次的判定输入值，OLED/告警帧直接显示用 */
    uint8_t alarm_type;  /* 责任通道的告警类型，组告警帧直接用，不用再查一遍表 */
    uint8_t rise;       /* 相比上次判定出现了"新情况"：档位升高，或责任通道换人 */
} bhm_alarm_result_t;

/*
 * 裂缝基准自标定。位移式测法（VL53L1X 平贴模型表面、镜头朝向实体材料）输出的
 * 是到反射面的距离，裂缝宽度 = |当前距离 - 基准距离|，而基准只能从现场读数据
 * 反推，不能写死在固件里。取 BHM_CRACK_CAL_N 次有效读数的中位数，避开单次野值；
 * ready 之前该通道永远不判超阈——读数不合格时宁可不上线，也不能误报。
 *
 * 当前节点2 用不到它：那条缝只做"非零即报警"的开合检测（缝闭合读 0mm 不响，
 * 缝一开有距离就响），不量宽度就不需要基准，节点侧 bhm_alarm_eval() 的 cal
 * 参数直接传 NULL。等目标板换成哑光白、VL53L1X 真的去量缝宽时再把 cal 接上。
 */
#define BHM_CRACK_CAL_N 5

typedef struct {
    uint16_t buf_a[BHM_CRACK_CAL_N];
    uint16_t buf_b[BHM_CRACK_CAL_N];
    uint16_t base_a;
    uint16_t base_b;
    uint8_t  cnt;
    uint8_t  ready;
} bhm_crack_cal_t;

/* 按硬件形态取阈值表。hw_num 与 bhm_hw_type_t 同值（1 倾斜 / 2 裂缝 / 3 环境） */
const bhm_alarm_cfg_set_t *bhm_alarm_cfg_get(uint8_t hw_num);

void bhm_alarm_state_init(bhm_alarm_state_t *st);

/*
 * 判定一次。sample_ms 是两次判定之间的真实间隔，必须按实际传：
 * 节点传本地读数周期，网关传该节点的遥测周期。
 * cal 传裂缝基准，没有裂缝传感器传 NULL（此时裂缝通道改看遥测里的有效位：
 * BHM_FLAG_CRACK_VALID / BHM_FLAG_CRACK2_VALID 任一置位即放行，
 * 两个都不置时该通道按正常处理）。
 */
void bhm_alarm_eval(uint8_t hw_num, const bhm_telemetry_t *tel, uint32_t sample_ms,
                    bhm_alarm_state_t *st, const bhm_crack_cal_t *cal,
                    bhm_alarm_result_t *res);

void bhm_crack_cal_init(bhm_crack_cal_t *cal);

/* 喂入一次有效读数，返回 1 表示基准本次刚刚建立（可以打条日志） */
int bhm_crack_cal_feed(bhm_crack_cal_t *cal, uint16_t raw_a, uint16_t raw_b);

void bhm_crack_cal_reset(bhm_crack_cal_t *cal);

const char *bhm_alarm_ch_name(int ch);

#endif
