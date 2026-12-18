#ifndef BHM_PROTOCOL_H
#define BHM_PROTOCOL_H

#include <stdint.h>

/*
 * 节点 <-> 网关 应用层帧格式
 *
 *  +-----+-----+---------+------+------+----------+------+
 *  | SOF | VER | NODE_ID | TYPE | LEN  | PAYLOAD  | CRC8 |
 *  | 1B  | 1B  | 1B      | 1B   | 1B   | 0..64B   | 1B   |
 *  +-----+-----+---------+------+------+----------+------+
 *
 *  CRC8 覆盖 VER 起到 PAYLOAD 结束（即整帧去掉 SOF 和 CRC8 自身）。
 *  多字节字段一律小端，节点与网关两端共用本头文件，避免手工对齐出错。
 */

#define BHM_FRAME_SOF   0xAA
#define BHM_FRAME_VER   0x01

#define BHM_PAYLOAD_MAX 64
#define BHM_FRAME_HDR_LEN 5                       /* SOF VER NODE_ID TYPE LEN */
#define BHM_FRAME_TAIL_LEN 1                      /* CRC8 */
#define BHM_FRAME_MAX_LEN (BHM_FRAME_HDR_LEN + BHM_PAYLOAD_MAX + BHM_FRAME_TAIL_LEN)

/* 帧内偏移 */
#define BHM_OFF_VER     1
#define BHM_OFF_NODE_ID 2
#define BHM_OFF_TYPE    3
#define BHM_OFF_LEN     4

/* 报文类型 */
typedef enum {
    BHM_MSG_REGISTER  = 0x01, /* 节点上线注册，载荷 bhm_register_t */
    BHM_MSG_HEARTBEAT = 0x02, /* 心跳，无载荷 */
    BHM_MSG_TELEMETRY = 0x10, /* 遥测上报，载荷 bhm_telemetry_t */
    BHM_MSG_ALARM     = 0x20, /* 告警事件，载荷 bhm_alarm_t */
    BHM_MSG_CMD       = 0xF0, /* 网关下行命令，载荷 bhm_cmd_t */
} bhm_msg_type_t;

/* 节点硬件形态，注册时上报，网关据此决定数据怎么解析 */
typedef enum {
    BHM_HW_TILT_VIB = 0x01, /* 倾斜 + 振动（MPU6050 六轴 + SW-420 振动开关） */
    BHM_HW_CRACK    = 0x02, /* 裂缝开合（VL53L1X 激光测距 ToF） */
    BHM_HW_ENVIRON  = 0x03, /* 温湿度（AHT20） */
    BHM_HW_COMPOSITE = 0x04, /* 多传感器合一节点 */
} bhm_hw_type_t;

/* 告警类型。只追加，不重排——平台侧 alarm service 与控制台按值显示 */
typedef enum {
    BHM_ALARM_TILT     = 0x01,
    BHM_ALARM_VIB      = 0x02,
    BHM_ALARM_CRACK    = 0x03,
    BHM_ALARM_TEMP     = 0x04,
    BHM_ALARM_NODE_OFF = 0x05, /* 网关判定节点掉线 */
    BHM_ALARM_HUMIDITY = 0x06, /* 环境节点湿度超限 */
    BHM_ALARM_SMOKE    = 0x07, /* 环境节点烟雾超限 */
    BHM_ALARM_ACC      = 0x08, /* 楼板异常振动（加速度幅值，装修冲击/超载） */
} bhm_alarm_type_t;

typedef enum {
    BHM_CMD_SET_PERIOD  = 0x01, /* 改上报周期，param 单位 100ms */
    BHM_CMD_SET_THRESHOLD = 0x02, /* 改本地告警门限 */
    BHM_CMD_REBOOT      = 0x03,
    BHM_CMD_SET_BASELINE = 0x04, /* 重标定裂缝基准，param 0 = 全部测点 */
} bhm_cmd_type_t;

/* ---- 载荷结构，packed 保证跨端字节一致 ---- */

typedef struct {
    uint8_t node_id;
    uint8_t hw_type;  /* bhm_hw_type_t */
    uint8_t fw_ver;
} __attribute__((packed)) bhm_register_t;

/* telemetry.flags 位定义。bit3~bit7 预留，新增开关量只占用新位，不改帧长 */
#define BHM_FLAG_VIB     0x01  /* bit0 振动开关(SW-420) */
/*
 * bit1 原定义是"声控"，全项目从来没有置过它（grep 不到任何 set 点），
 * 2026-11-11 起改作 crack_width2 的有效位。帧长和布局都没动，只是语义换了；
 * 旧固件这一位恒 0，含义退化成"没说"，不会误判成有效。
 */
#define BHM_FLAG_CRACK2_VALID 0x02  /* bit1 crack_width2(VL53L1X) 本帧是有效测距 */
#define BHM_FLAG_PIR     0x04  /* bit2 人体/接近 */
#define BHM_FLAG_SMOKE   0x08  /* bit3 烟雾(MQ-2 数字量，低有效，1=超阈) */
#define BHM_FLAG_BUZZER  0x10  /* bit4 本节点蜂鸣器正在响 */
#define BHM_FLAG_ALARM   0x20  /* bit5 本节点有通道处于告警态（网关/云端不看单独帧也能知道） */
/*
 * bit6 crack_width 这一帧是有效测量（K230D/UART：自带 valid=1 且链路未超时）。
 * bit1 crack_width2 的有效位见上面的 BHM_FLAG_CRACK2_VALID（VL53L1X/I2C：
 * 驱动翻译后的用户状态为 0，含 0mm——缝闭合时就是 0）。
 *
 * 两条来源各有各的有效位，云平台上才能分清"0mm"是测到了还是没数据：
 *   crack_valid=1, crack_width=0  -> 缝闭合，正常
 *   crack_valid=0, crack_width=0  -> 没数据，去查链路
 * 两个位都不置时 bhm_alarm.c 的裂缝闸门关着，通道整体按正常处理，
 * 不会把读失败时的 0 当成"缝闭合"。
 */
#define BHM_FLAG_CRACK_VALID 0x40

/* 定点数：倾角 0.01 度，振动 mg，裂缝 0.01mm，温度 0.01 摄氏度，湿度 0.01%RH，
 * light / crack_width 在环境节点上分别是 mV。 */
typedef struct {
    uint8_t  node_id;
    uint8_t  seq;            /* 节点侧递增，网关用于发现丢包 */
    int16_t  tilt_pitch;
    int16_t  tilt_roll;
    uint16_t vibration;
    uint16_t crack_width;    /* 裂缝测点 1，0.01mm；环境节点复用为 MQ-2 AOUT 电压 mV */
    uint16_t crack_width2;   /* 裂缝测点 2，0.01mm；单测点节点保持 0 */
    int16_t  temperature;
    uint16_t humidity;
    uint16_t light;   /* AP3216C 环境光原始值；环境节点为 GL5516 分压 mV */
    uint8_t  flags;   /* BHM_FLAG_xxx */
} __attribute__((packed)) bhm_telemetry_t;

typedef struct {
    uint8_t node_id;
    uint8_t alarm_type; /* bhm_alarm_type_t */
    uint8_t level;      /* 1 提示 2 警告 3 严重 */
    uint8_t reserved;
    int16_t value;      /* 触发瞬间的相关读数 */
} __attribute__((packed)) bhm_alarm_t;

typedef struct {
    uint8_t  target_node; /* 0 表示广播给所有节点 */
    uint8_t  cmd;         /* bhm_cmd_type_t */
    uint16_t param;
} __attribute__((packed)) bhm_cmd_t;

/* 解帧结果 */
typedef struct {
    uint8_t node_id;
    uint8_t type;
    uint8_t len;
    uint8_t payload[BHM_PAYLOAD_MAX];
} bhm_frame_t;

/* 流式解析器状态，每个连接一份，跨 write 分包也能拼回 */
typedef struct {
    uint8_t  buf[BHM_FRAME_MAX_LEN];
    uint16_t len;
    uint32_t resync;   /* 失步次数，用于诊断链路质量 */
    uint32_t crc_err;
} bhm_parser_t;

/* bhm_parser_feed 的负返回码，区分失步与校验失败 */
#define BHM_PARSER_ERR_RESYNC (-1)
#define BHM_PARSER_ERR_CRC    (-2)

uint8_t bhm_crc8(const uint8_t *data, uint16_t len);

void bhm_parser_init(bhm_parser_t *parser);

/*
 * 喂入一个字节。
 * 返回 1 表示解出一帧（out 有效）；0 表示还需继续喂；
 * BHM_PARSER_ERR_RESYNC 表示帧失步被丢弃；
 * BHM_PARSER_ERR_CRC 表示整帧收齐但 CRC8 校验失败。
 * 后两者调用方可用于分别统计链路质量。
 */
int bhm_parser_feed(bhm_parser_t *parser, uint8_t byte, bhm_frame_t *out);

/*
 * 组帧。out 至少需要 BHM_FRAME_HDR_LEN + payload_len + BHM_FRAME_TAIL_LEN 字节。
 * 返回整帧长度，失败返回负数。
 */
int bhm_frame_pack(uint8_t *out, uint16_t out_size, uint8_t node_id, uint8_t type,
                   const uint8_t *payload, uint8_t payload_len);

#endif
