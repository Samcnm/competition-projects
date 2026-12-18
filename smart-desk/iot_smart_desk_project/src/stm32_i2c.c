#include "stm32_i2c.h"
#include "iot_i2c.h"
#include <stdio.h>

#define I2C_HANDLE  EI2C0_M2

void stm32_i2c_send_data(double temp, double humi, double lum,
                         int light_state, int lift_state,
                         float smoke_ppm, int fan_state,
                         int height_mm, int seat_state)
{
    char buf[100];
    int len = snprintf(buf, sizeof(buf),
                       "%.1f,%.1f,%.1f,%d,%d,%.0f,%d,%d,%d\n",
                       temp, humi, lum, light_state, lift_state,
                       (double)smoke_ppm, fan_state,
                       height_mm, seat_state);
    unsigned int ret = IoTI2cWrite(I2C_HANDLE, STM32_I2C_ADDR,
                                   (const unsigned char *)buf,
                                   (unsigned int)len);
    if (ret != 0) {
        printf("[STM32] I2C write fail, ret=%u\n", ret);
    }
}

void stm32_i2c_send_motor_cmd(int motor_cmd)
{
    char buf[16];
    int len = snprintf(buf, sizeof(buf), "MOTOR:%d\n", motor_cmd);
    unsigned int ret = IoTI2cWrite(I2C_HANDLE, STM32_I2C_ADDR,
                                   (const unsigned char *)buf,
                                   (unsigned int)len);
    if (ret != 0) {
        printf("[STM32] Motor cmd fail, ret=%u\n", ret);
    } else {
        printf("[STM32] Motor cmd sent: %d\n", motor_cmd);
    }
}

void stm32_i2c_send_fan_cmd(int on)
{
    char buf[8];
    int len = snprintf(buf, sizeof(buf), "FAN:%d\n", on ? 1 : 0);
    unsigned int ret = IoTI2cWrite(I2C_HANDLE, STM32_I2C_ADDR,
                                   (const unsigned char *)buf,
                                   (unsigned int)len);
    if (ret != 0) {
        printf("[STM32] Fan cmd FAIL, ret=%u\n", ret);
    } else {
        printf("[STM32] Fan cmd OK: %s", buf);
    }
}

void stm32_i2c_send_led(uint8_t r, uint8_t g, uint8_t b)
{
    char buf[20];
    int len = snprintf(buf, sizeof(buf), "LED:%d,%d,%d\n", r, g, b);
    unsigned int ret = IoTI2cWrite(I2C_HANDLE, STM32_I2C_ADDR,
                                   (const unsigned char *)buf,
                                   (unsigned int)len);
    if (ret != 0)
        printf("[STM32] LED cmd fail, ret=%u\n", ret);
}
