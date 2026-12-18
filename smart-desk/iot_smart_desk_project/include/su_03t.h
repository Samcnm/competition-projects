#ifndef __SU_03T_H__
#define __SU_03T_H__

#include <stdint.h>

/* SU-03T 命令码 — 与 smartpi.cn 配置一致 */

/* 唤醒 */
enum wakeup_command {
    wakeup_uni = 0x0001,    /* "星砚星砚" → 00 01 */
};

/* 灯光 */
enum light_command {
    light_state_on  = 0x0101,   /* 打开台灯/开灯/我回来了 */
    light_state_off = 0x0102,   /* 关闭台灯/关灯/睡觉了/我出去了 */
};

/* 电机 */
enum motor_command {
    motor_up   = 0x0201,    /* 电机上升 */
    motor_down = 0x0202,    /* 电机下降 */
    motor_off  = 0x0203,    /* 关闭电机 */
};

/* 查询 */
enum temperature_command {
    temperature_get  = 0x0301,   /* 温度/当前温度 */
    humidity_get     = 0x0302,   /* 湿度/当前湿度 */
    illumination_get = 0x0303,   /* 光照/光照强度 */
};

/* 报警 */
enum alarm_command {
    smoke_alarm      = 0x0401,   /* 烟雾/可燃气体报警 */
    sedentary_alarm  = 0x0402,   /* 久坐提醒 */
    posture_alarm    = 0x0403,   /* 坐姿不良提醒 */
};

void su03t_send_double_msg(uint8_t index, double dat);

#endif
