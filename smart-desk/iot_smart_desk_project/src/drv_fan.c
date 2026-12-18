/**
 * 风扇驱动 — 通过 I2C 发给 STM32 TB6612 B 通道
 */
#include "drv_fan.h"
#include "stm32_i2c.h"
#include <stdio.h>

static bool g_fan_state = false;

void fan_dev_init(void) {
    printf("[FAN] via STM32 TB6612 B-channel\n");
}

void fan_set_state(bool state) {
    if (state == g_fan_state) return;
    stm32_i2c_send_fan_cmd(state);
    printf("[FAN] %s\n", state ? "ON" : "OFF");
    g_fan_state = state;
}

bool get_fan_state(void) {
    return g_fan_state;
}
