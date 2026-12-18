#ifndef BSP_OLED_I2C_H
#define BSP_OLED_I2C_H

#include "zf_common_headfile.h"

#define OLED_I2C_STATUS_READY (0x07)

uint8 oled_i2c_init(void);
uint8 oled_i2c_bus_state(void);
uint8 oled_i2c_address(void);
void oled_i2c_show_line_state(const volatile uint8 sensor[8], uint8 active_count,
                              int16 error, uint8 status);
void oled_i2c_show_task_state(uint8 task, uint8 state, uint32 elapsed_ms,
                              uint8 active_count, int16 error);

#endif
