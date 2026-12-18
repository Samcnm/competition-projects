#ifndef __STM32_I2C_H__
#define __STM32_I2C_H__

#include <stdint.h>

#define STM32_I2C_ADDR  0x10

/* 电机控制指令 */
#define MOTOR_STOP  0
#define MOTOR_UP    1
#define MOTOR_DOWN  2

void stm32_i2c_send_data(double temp, double humi, double lum,
                         int light_state, int lift_state,
                         float smoke_ppm, int fan_state,
                         int height_mm, int seat_state);
void stm32_i2c_send_motor_cmd(int motor_cmd);
void stm32_i2c_send_led(uint8_t r, uint8_t g, uint8_t b);
void stm32_i2c_send_fan_cmd(int on);

#endif
