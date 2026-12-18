/**
 * MQ-2 烟雾/可燃气体传感器驱动 — ADC4
 * 从 e2_iot_smart_security 迁移适配
 */

#include "drv_mq2.h"

#include <stdio.h>
#include <string.h>
#include <math.h>

#include "iot_errno.h"
#include "iot_adc.h"

#define CAL_PPM  20     /* 校准环境 PPM 值 */
#define RL       1      /* 负载电阻阻值 (KΩ) */

static float m_r0;      /* 元件在干净空气中的阻值 */

#define MQ2_ADC_CHANNEL 4

unsigned int mq2_dev_init(void)
{
    unsigned int ret = IoTAdcInit(MQ2_ADC_CHANNEL);
    if (ret != IOT_SUCCESS) {
        printf("[MQ2] ADC4 init fail, ret=%u\n", ret);
    } else {
        printf("[MQ2] ADC4 init OK\n");
    }
    return ret;
}

static float adc_get_voltage(void)
{
    unsigned int ret;
    unsigned int data = 0;
    ret = IoTAdcGetVal(MQ2_ADC_CHANNEL, &data);
    if (ret != IOT_SUCCESS) {
        printf("[MQ2] ADC read fail\n");
        return 0.0;
    }
    return (float)(data * 3.3 / 1024.0);
}

void mq2_ppm_calibration(void)
{
    float voltage = adc_get_voltage();
    float rs = (5.0f - voltage) / voltage * RL;
    m_r0 = rs / powf(CAL_PPM / 613.9f, 1.0f / -2.074f);
    printf("[MQ2] Calibrated R0=%.2f\n", (double)m_r0);
}

float get_mq2_ppm(void)
{
    float voltage = adc_get_voltage();
    float rs = (5.0f - voltage) / voltage * RL;
    float ppm = 613.9f * powf(rs / m_r0, -2.074f);
    return ppm;
}
