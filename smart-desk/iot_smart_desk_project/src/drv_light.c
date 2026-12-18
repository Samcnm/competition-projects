#include "drv_light.h"
#include "iot_gpio.h"

#define LED_R  GPIO0_PB5
#define LED_G  GPIO0_PB4
#define LED_B  GPIO1_PD0

static bool g_light_state = false;

void light_dev_init(void)
{
    IoTGpioInit(LED_R); IoTGpioSetDir(LED_R, IOT_GPIO_DIR_OUT);
    IoTGpioInit(LED_G); IoTGpioSetDir(LED_G, IOT_GPIO_DIR_OUT);
    IoTGpioInit(LED_B); IoTGpioSetDir(LED_B, IOT_GPIO_DIR_OUT);
}

void light_set_state(bool state)
{
    if (state == g_light_state) return;
    g_light_state = state;
    if (state) {
        IoTGpioSetOutputVal(LED_R, IOT_GPIO_VALUE1);
        IoTGpioSetOutputVal(LED_G, IOT_GPIO_VALUE1);
        IoTGpioSetOutputVal(LED_B, IOT_GPIO_VALUE1);
    } else {
        IoTGpioSetOutputVal(LED_R, IOT_GPIO_VALUE0);
        IoTGpioSetOutputVal(LED_G, IOT_GPIO_VALUE0);
        IoTGpioSetOutputVal(LED_B, IOT_GPIO_VALUE0);
    }
}

void light_set_brightness(int percent)
{
    light_set_state(percent > 50);
}

int get_light_state(void)
{
    return g_light_state;
}
