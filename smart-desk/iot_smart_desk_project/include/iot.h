#ifndef _IOT_H_
#define _IOT_H_

#include <stdbool.h>

typedef struct
{
    double illumination;
    double temperature;
    double humidity;
    int    motor_state;      /* 0=停止 1=上升 2=下降 */
    bool   light_state;
    bool   auto_state;
    /* 新增字段 */
    float  smoke_ppm;
    int    seat_state;      /* 0=离座 1=就座 */
    int    desk_height;     /* 桌面高度 mm */
    int    sitting_minutes; /* 久坐分钟 */
    int    focus_score;     /* 专注度 0-100 */
    char   posture_name[16];/* 坐姿名称 */
    float  head_pitch;      /* 低头角度 */
    int    fan_state;       /* 0=关 1=开 */
    int    fan_mode;        /* 0=自动 1=手动开 2=手动关 */
} e_iot_data;

/* 已有命令 */
#define IOT_CMD_LIGHT_ON   0x01
#define IOT_CMD_LIGHT_OFF  0x02
#define IOT_CMD_LIFT_UP    0x03
#define IOT_CMD_LIFT_DOWN  0x04
#define IOT_CMD_LIFT_STOP 0x12
#define IOT_CMD_AUTO_ON    0x05
#define IOT_CMD_AUTO_OFF   0x06
/* 新增命令 */
#define IOT_CMD_FAN_AUTO       0x07
#define IOT_CMD_FAN_MANUAL_ON  0x08
#define IOT_CMD_FAN_MANUAL_OFF 0x09
#define IOT_CMD_AUTO_LIGHT_ON  0x0A
#define IOT_CMD_AUTO_LIGHT_OFF 0x0B
#define IOT_CMD_AUTO_FAN_ON    0x0C
#define IOT_CMD_AUTO_FAN_OFF   0x0D
#define IOT_CMD_BEEP_SILENCE   0x0E
#define IOT_CMD_SET_FAN_TEMP   0x0F
#define IOT_CMD_SET_SMOKE_ALARM 0x10
#define IOT_CMD_SET_SEDENTARY  0x11

int wait_message();
void mqtt_init();
unsigned int mqtt_is_connected();
void send_msg_to_mqtt(e_iot_data *iot_data);

#endif
