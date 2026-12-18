/**
 * 蜂鸣器驱动 — PWM5，报警时间歇响
 */

#include "drv_beep.h"
#include "iot_pwm.h"
#include <stdio.h>

static bool g_beep_state = false;

#define BEEP_PWM_HANDLE EPWMDEV_PWM5_M0

void beep_dev_init(void)
{
    IoTPwmInit(BEEP_PWM_HANDLE);
    printf("[BEEP] PWM5 init OK\n");
}

void beep_alarm_on(void)
{
    if (g_beep_state) return;
    IoTPwmStart(BEEP_PWM_HANDLE, 50, 1000);
    g_beep_state = true;
    printf("[BEEP] Alarm ON\n");
}

void beep_alarm_off(void)
{
    if (!g_beep_state) return;
    IoTPwmStop(BEEP_PWM_HANDLE);
    g_beep_state = false;
    printf("[BEEP] Alarm OFF\n");
}

bool get_beep_state(void)
{
    return g_beep_state;
}
