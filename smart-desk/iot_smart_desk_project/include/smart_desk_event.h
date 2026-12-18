#ifndef __SMART_HOME_EVENT_H__
#define __SMART_HOME_EVENT_H__

#include "stdint.h"
#include "stdbool.h"

typedef enum event_type {
    event_key_press = 1,
    event_iot_cmd,
    event_k230d_cmd,
    event_su03t,
    event_k230d_vision,   /* K230D 视觉数据更新(presence/pose/gesture) */
} event_type_t;

typedef struct event_info {
    event_type_t event;
    union {
        uint8_t key_no;
        int iot_data;
        int k230d_data;
        int su03t_data;
        int vision_code;    /* 视觉事件子类型 */
    } data;
} event_info_t;

/* 视觉事件子类型 */
#define VISION_PRESENCE  1    /* 有人/无人变化 */
#define VISION_POSTURE   2    /* 姿态/专注度更新 */
#define VISION_GESTURE   3    /* 手势识别 */
#define VISION_ALERT     4    /* 异常检测报警 */

/* K230D 视觉数据（k230d_comm.c 写入，smart_desk.c 读取） */
extern volatile int   k230d_presence;   /* 0=无人 1=有人 */
extern volatile int   k230d_gesture;    /* 手势码 */
extern volatile float k230d_pitch;      /* 俯仰角(度) */
extern volatile float k230d_yaw;        /* 偏航角(度) */
extern volatile float k230d_score;      /* 专注度 0~100 */
extern volatile float k230d_ear;        /* 眼睛宽高比 */
extern volatile char  k230d_alert_type[32]; /* 报警类型 */
extern volatile int   k230d_alert_level;   /* 0=low 1=medium 2=high */

void smart_home_event_init(void);
void smart_home_event_send(event_info_t *event);
int  smart_home_event_wait(event_info_t *event, int timeoutMs);

#endif
