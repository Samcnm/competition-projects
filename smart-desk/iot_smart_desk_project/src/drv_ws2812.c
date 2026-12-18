/**
 * WS2812B 驱动 — RK2206 GPIO PA5, GRB 顺序
 * 用 LzGpioSetVal 直写硬件 + 纯 NOP 延时
 */
#include "drv_ws2812.h"
#include "iot_gpio.h"
#include "lz_hardware/gpio.h"
#include "los_task.h"
#include <stdio.h>
#include <stdint.h>

#define PIN 0x05  /* PA5 */

static uint8_t buf[WS2812_LED_COUNT * 3];  /* GRB × N */

void ws2812_init(void) {
    IoTGpioInit(PIN);
    IoTGpioSetDir(PIN, IOT_GPIO_DIR_OUT);
    ws2812_set_all(0, 0, 0);
}

void ws2812_set_all(uint8_t r, uint8_t g, uint8_t b) {
    for (int i = 0; i < WS2812_LED_COUNT; i++) {
        buf[i * 3 + 0] = g;
        buf[i * 3 + 1] = r;
        buf[i * 3 + 2] = b;
    }

    /* 逐 bit 发送: 1 位 = 833ns 高 + 417ns 低, 0 位 = 417ns 高 + 833ns 低 */
    for (int i = 0; i < WS2812_LED_COUNT * 24; i++) {
        int bit = (buf[i / 8] >> (7 - (i % 8))) & 1;

        LzGpioSetVal(PIN, LZGPIO_LEVEL_HIGH);
        if (bit) {
            for (volatile int j = 0; j < 40; j++) __asm__("nop");  /* ~400ns */
            LzGpioSetVal(PIN, LZGPIO_LEVEL_LOW);
            for (volatile int j = 0; j < 20; j++) __asm__("nop");  /* ~200ns */
        } else {
            for (volatile int j = 0; j < 15; j++) __asm__("nop");  /* ~150ns */
            LzGpioSetVal(PIN, LZGPIO_LEVEL_LOW);
            for (volatile int j = 0; j < 40; j++) __asm__("nop");  /* ~400ns */
        }
    }

    LzGpioSetVal(PIN, LZGPIO_LEVEL_LOW);
    LOS_Msleep(1);  /* >50µs reset */
}

void ws2812_posture_update(int state) {
    static int prev = -1, blink = 0;
    blink++;

    switch (state) {
    case 0: if (prev != 0) { ws2812_set_all(0, 0, 0); prev = 0; } break;
    case 1: if (prev != 1) { ws2812_set_all(0, 30, 0); prev = 1; } break;
    case 2: case 3:
        ws2812_set_all((blink & 1) ? 30 : 0, 0, 0); prev = state; break;
    case 4: {
        uint8_t v = (blink % 60 < 30) ? (blink % 30) * 2 : 60 - (blink % 30) * 2;
        ws2812_set_all(0, 0, v); prev = 4; break;
    }}
}
