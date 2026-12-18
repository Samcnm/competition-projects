/*
 * Copyright (c) 2024 Beijing HuaQingYuanJian Education Technology Co., Ltd.
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "hal_bsp_aht20.h"
#include "stdio.h"
#include "pinctrl.h"
#include "i2c.h"
#include "securec.h"
#include "soc_osal.h"
#include "common_def.h"

#define AHT20_CMD_CALIBRATION 0xBE   // 初始化（校准）命令
#define AHT20_CMD_CALIBRATION_ARG0 0x08
#define AHT20_CMD_CALIBRATION_ARG1 0x00

#define AHT20_CMD_TRIGGER 0xAC       // 触发测量命令
#define AHT20_CMD_TRIGGER_ARG0 0x33
#define AHT20_CMD_TRIGGER_ARG1 0x00

#define AHT20_CMD_RESET 0xBA         // 软复位命令
#define AHT20_CMD_STATUS 0x71        // 获取状态命令

/*
 * STATUS 命令回复：
 * 1. 初始化后触发测量之前，STATUS 只回复 1B 状态值；
 * 2. 触发测量之后，STATUS 回复 6B：1B 状态值 + 2B 湿度 + 4b 湿度 + 4b 温度 + 2B 温度
 *      RH = Srh / 2^20 * 100%
 *      T  = St  / 2^20 * 200 - 50
 */
#define AHT20_STATUS_BUSY_SHIFT 7    // bit[7] Busy indication
#define AHT20_STATUS_BUSY_MASK (0x1 << AHT20_STATUS_BUSY_SHIFT)
#define AHT20_STATUS_CALI_SHIFT 3    // bit[3] CAL Enable
#define AHT20_STATUS_CALI_MASK (0x1 << AHT20_STATUS_CALI_SHIFT)

#define AHT20_STATUS_RESPONSE_MAX 6
#define AHT20_RESLUTION (1 << 20)    // 2^20
#define AHT20_MAX_RETRY 10

static uint32_t AHT20_Read(uint8_t *buffer, uint32_t buffLen)
{
    i2c_data_t data = {0};
    data.receive_buf = buffer;
    data.receive_len = buffLen;

    uint32_t retval = uapi_i2c_master_read(AHT20_I2C_IDX, AHT20_I2C_ADDR, &data);
    if (retval != ERRCODE_SUCC) {
        printf("AHT20 read fail:0x%x\n", retval);
        return retval;
    }
    return ERRCODE_SUCC;
}

static uint32_t AHT20_Write(const uint8_t *buffer, uint32_t buffLen)
{
    i2c_data_t data = {0};
    data.send_buf = (uint8_t *)buffer;
    data.send_len = buffLen;

    uint32_t retval = uapi_i2c_master_write(AHT20_I2C_IDX, AHT20_I2C_ADDR, &data);
    if (retval != ERRCODE_SUCC) {
        printf("AHT20 write(%02x) fail:0x%x\n", buffer[0], retval);
        return retval;
    }
    return ERRCODE_SUCC;
}

static uint8_t aht20_status_busy(uint8_t status)
{
    return (uint8_t)((status & AHT20_STATUS_BUSY_MASK) >> AHT20_STATUS_BUSY_SHIFT);
}

static uint8_t aht20_status_cali(uint8_t status)
{
    return (uint8_t)((status & AHT20_STATUS_CALI_MASK) >> AHT20_STATUS_CALI_SHIFT);
}

static uint32_t AHT20_StatusCommand(void)
{
    uint8_t cmd[] = {AHT20_CMD_STATUS};
    return AHT20_Write(cmd, sizeof(cmd));
}

static uint32_t AHT20_ResetCommand(void)
{
    uint8_t cmd[] = {AHT20_CMD_RESET};
    return AHT20_Write(cmd, sizeof(cmd));
}

static uint32_t AHT20_CalibrateCommand(void)
{
    uint8_t cmd[] = {AHT20_CMD_CALIBRATION, AHT20_CMD_CALIBRATION_ARG0, AHT20_CMD_CALIBRATION_ARG1};
    return AHT20_Write(cmd, sizeof(cmd));
}

errcode_t AHT20_Init(void)
{
    uint8_t buffer[AHT20_STATUS_RESPONSE_MAX] = {0};

    /*
     * 总线可能已被调用方拉起来过（bhm_sensors_init 先 init 一次再调本函数）。
     * uapi_i2c_master_init 见到 init_flag 已置位就提前返回 ERRCODE_I2C_ALREADY_INIT，
     * 并且什么都不做——必须放它过去，否则后面的状态字读取被整段跳过。
     */
    uint32_t ret = uapi_i2c_master_init(AHT20_I2C_IDX, AHT20_I2C_SPEED, I2C_MASTER_ADDR);
    if (ret != ERRCODE_SUCC && ret != ERRCODE_I2C_ALREADY_INIT) {
        printf("AHT20 i2c init fail:0x%x\n", ret);
        return (errcode_t)ret;
    }

    /* 读温湿度之前先看状态字的校准使能位 bit[3] 是否为 1，不为 1 就软复位 + 重新校准 */
    ret = AHT20_StatusCommand();
    if (ret != ERRCODE_SUCC) {
        return (errcode_t)ret;
    }
    ret = AHT20_Read(buffer, sizeof(buffer));
    if (ret != ERRCODE_SUCC) {
        return (errcode_t)ret;
    }

    if (aht20_status_busy(buffer[0]) || !aht20_status_cali(buffer[0])) {
        ret = AHT20_ResetCommand();
        if (ret != ERRCODE_SUCC) {
            return (errcode_t)ret;
        }
        osal_msleep(AHT20_STARTUP_TIME_MS);
        ret = AHT20_CalibrateCommand();
        if (ret != ERRCODE_SUCC) {
            return (errcode_t)ret;
        }
        osal_msleep(AHT20_CALIBRATION_TIME_MS);
    }
    return ERRCODE_SUCC;
}

errcode_t AHT20_ReadData(float *temp, float *humi)
{
    if (temp == NULL || humi == NULL) {
        return ERRCODE_FAIL;
    }

    uint8_t cmd[] = {AHT20_CMD_TRIGGER, AHT20_CMD_TRIGGER_ARG0, AHT20_CMD_TRIGGER_ARG1};
    uint32_t ret = AHT20_Write(cmd, sizeof(cmd));
    if (ret != ERRCODE_SUCC) {
        return (errcode_t)ret;
    }
    osal_msleep(AHT20_MEASURE_TIME_MS);

    uint8_t buffer[AHT20_STATUS_RESPONSE_MAX] = {0};
    ret = AHT20_Read(buffer, sizeof(buffer));
    if (ret != ERRCODE_SUCC) {
        return (errcode_t)ret;
    }

    /* bit[7] 为 1 表示传感器还在转换，最多再等 10 轮 */
    uint32_t i = 0;
    for (i = 0; aht20_status_busy(buffer[0]) && i < AHT20_MAX_RETRY; i++) {
        osal_msleep(10);
        ret = AHT20_Read(buffer, sizeof(buffer));
        if (ret != ERRCODE_SUCC) {
            return (errcode_t)ret;
        }
    }
    if (i >= AHT20_MAX_RETRY) {
        printf("AHT20 always busy!\n");
        return ERRCODE_FAIL;
    }

    uint32_t humiRaw = buffer[1];
    humiRaw = (humiRaw << 8) | buffer[2];                    // 左移8位或 buffer[2]
    humiRaw = (humiRaw << 4) | ((buffer[3] & 0xF0) >> 4);    // 左移4位或 buffer[3] 高4位
    *humi = (float)humiRaw / (float)AHT20_RESLUTION * 100;   // 100 量程

    uint32_t tempRaw = buffer[3] & 0x0F;
    tempRaw = (tempRaw << 8) | buffer[4];                    // 左移8位或 buffer[4]
    tempRaw = (tempRaw << 8) | buffer[5];                    // 左移8位或 buffer[5]
    *temp = (float)tempRaw / (float)AHT20_RESLUTION * 200 - 50; // 200 -50 量程

    return ERRCODE_SUCC;
}
