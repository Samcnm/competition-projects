/**
 * VL53L1X ToF 测距驱动 — RK2206 + AD19-08J 模块
 *
 * 基于 ST SW-IMG009 v3.5.5 简单 ULD API 移植
 * I2C 使用 LzI2cWrite/LzI2cReadReg (绕过 LzI2cWriteReg 的 flags bug)
 */

#include "drv_vl53l1x.h"
#include "iot_i2c.h"
#include "lz_hardware/i2c.h"
#include "iot_gpio.h"
#include "los_task.h"
#include <stdio.h>

#define I2C_BUS     0            /* EI2C0_M2 hardware bus */
#define VL53_7BIT   0x29         /* 默认 7-bit 地址 */

/* XSHUT GPIO (PC4-PC7 已被占用,改用空闲脚) */
#define XSHUT1  GPIO0_PA3  /* J1-18: VL#1 前方 */
#define XSHUT2  GPIO0_PA2  /* J1-17: VL#2 左侧 */
#define XSHUT3  GPIO0_PB7  /* J2-11: VL#3 右侧 */
#define XSHUT4  GPIO0_PB6  /* J2-12: VL#4 下方 */

/* ── ST 官方默认配置块 (91字节, 寄存器 0x2D~0x87) ── */
static const uint8_t VL53_CONFIG[] = {
    0x00,0x00,0x00,0x01,0x02,0x00,0x02,0x08,0x00,0x08,0x10,0x01,0x01,0x00,0x00,0x00,
    0x00,0xff,0x00,0x0F,0x00,0x00,0x00,0x00,0x00,0x20,0x0b,0x00,0x00,0x02,0x0a,0x21,
    0x00,0x00,0x05,0x00,0x00,0x00,0x00,0xc8,0x00,0x00,0x38,0xff,0x01,0x00,0x08,0x00,
    0x00,0x01,0xcc,0x0f,0x01,0xf1,0x0d,0x01,0x68,0x00,0x80,0x08,0xb8,0x00,0x00,0x00,
    0x00,0x0f,0x89,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x01,0x0f,0x0d,0x0e,0x0e,0x00,
    0x00,0x02,0xc7,0xff,0x9B,0x00,0x00,0x00,0x01,0x00,0x00
};

/* ── I2C 底层 ── */
static int wr8(uint8_t addr, uint16_t reg, uint8_t v) {
    uint8_t buf[3] = {reg >> 8, reg & 0xFF, v};
    return LzI2cWrite(I2C_BUS, addr, buf, 3) ? -1 : 0;
}
static int rd8(uint8_t addr, uint16_t reg, uint8_t *v) {
    uint8_t ra[2] = {reg >> 8, reg & 0xFF};
    return LzI2cReadReg(I2C_BUS, addr, ra, 2, v, 1) ? -1 : 0;
}
static int rd16(uint8_t addr, uint16_t reg, uint16_t *v) {
    uint8_t ra[2] = {reg >> 8, reg & 0xFF}, d[2];
    if (LzI2cReadReg(I2C_BUS, addr, ra, 2, d, 2)) return -1;
    *v = ((uint16_t)d[0] << 8) | d[1];
    return 0;
}

/* ── XSHUT GPIO 提前初始化（在 I2C 通信前调用）── */
void vl53l1x_xshut_early_init(void) {
    unsigned int pins[] = {XSHUT1, XSHUT2, XSHUT3, XSHUT4};
    for (int i = 0; i < 4; i++) {
        IoTGpioInit(pins[i]);
        IoTGpioSetDir(pins[i], IOT_GPIO_DIR_OUT);
        IoTGpioSetOutputVal(pins[i], IOT_GPIO_VALUE0);  /* 全部关断 */
    }
    printf("[VL53L1X] XSHUT pins all LOW\n");
}

static void xshut_set(int idx, int val) {
    unsigned int pins[] = {XSHUT1, XSHUT2, XSHUT3, XSHUT4};
    IoTGpioSetOutputVal(pins[idx], val ? IOT_GPIO_VALUE1 : IOT_GPIO_VALUE0);
}

/* ── 单个传感器初始化 (默认地址 0x29) ── */
static int sensor_init_default(void) {
    for (int i = 0; i < 91; i++)
        wr8(VL53_7BIT, 0x002D + i, VL53_CONFIG[i]);

    wr8(VL53_7BIT, 0x0087, 0x40);  /* StartRanging */
    uint8_t rdy = 0;
    for (int i = 0; i < 3000 && !rdy; i++) {
        uint8_t p, s;
        rd8(VL53_7BIT, 0x0030, &p);
        uint8_t ip = !((p & 0x10) >> 4);
        rd8(VL53_7BIT, 0x0031, &s);
        rdy = ((s & 1) == ip) ? 1 : 0;
        if (!rdy) LOS_Msleep(1);
    }
    wr8(VL53_7BIT, 0x0086, 0x01);  /* ClearInterrupt */
    wr8(VL53_7BIT, 0x0087, 0x00);  /* StopRanging */
    wr8(VL53_7BIT, 0x0008, 0x09);  /* VHV config */
    wr8(VL53_7BIT, 0x000B, 0x00);
    return 1;
}

/* ── 配置单个传感器 (长距 4m / 50ms / 连续测距) ── */
static void sensor_config(uint8_t addr) {
    wr8(addr, 0x0040, 2);   /* DistanceMode = Long */
    wr8(addr, 0x005E, 0xcc); wr8(addr, 0x005F, 0x0f);
    wr8(addr, 0x0061, 0xf1); wr8(addr, 0x0062, 0x0d);  /* Timing 50ms */
    wr8(addr, 0x0087, 0x40);  /* StartRanging */
}

/* ── 公开 API ── */

int vl53l1x_ping(uint8_t addr) {
    uint16_t mid;
    if (rd16(addr, 0x010F, &mid)) return -1;
    return (mid == 0xEACC) ? 0 : -1;
}

int vl53l1x_read_mm(uint8_t addr) {
    uint16_t mm = 0;
    if (rd16(addr, 0x0096, &mm)) return -1;
    wr8(addr, 0x0086, 0x01);
    return (int)mm;
}

int vl53l1x_init_all(void) {
    uint8_t addrs[] = {0x30, 0x31, 0x32, 0x33};
    const char *names[] = {"Front", "Left", "Right", "Down"};

    /* I2C 由 i2c_dev_init() 预先初始化, XSHUT 由 vl53l1x_xshut_early_init() 预先拉低 */

    /* 确保全部关断 */
    for (int i = 0; i < 4; i++) xshut_set(i, 0);
    LOS_Msleep(2);

    /* 逐个上电、初始化、改地址 */
    for (int i = 0; i < 4; i++) {
        xshut_set(i, 1);
        LOS_Msleep(2);

        sensor_init_default();
        wr8(VL53_7BIT, 0x0001, addrs[i]);  /* 改 I2C 地址 */

        printf("[VL53L1X] %s @ 0x%02X OK\n", names[i], addrs[i]);
    }

    /* 统一配置并启动 */
    for (int i = 0; i < 4; i++)
        sensor_config(addrs[i]);

    printf("[VL53L1X] All 4 sensors ready\n");
    return 0;
}

/* 电机干扰导致传感器离线时调用 —— 仅重初始化传感器，不重置 I2C 硬件 */
int vl53l1x_recover(void) {
    printf("[VL53L1X] Recovering...\n");
    /* 注意: 不调用 IoTI2cInit，因为 I2C0 总线上还有 STM32(0x10)，
     * 重新初始化 I2C 硬件会冲击 IoTI2cWrite 的状态，导致风扇/电机控制失败 */
    return vl53l1x_init_all();
}
