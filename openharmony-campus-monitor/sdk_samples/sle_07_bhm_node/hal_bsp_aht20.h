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

/* 从 SDK 自带例程 demo/004_aht20 移植到节点样例：
 * osDelay -> osal_msleep、去掉 cmsis_os2 依赖，
 * 并把例程里"成功和失败都返回 0"的歧义返回值统一成 errcode。 */

#ifndef HAL_BSP_AHT20_H
#define HAL_BSP_AHT20_H

#include <stdint.h>
#include "errcode.h"

#define AHT20_I2C_ADDR 0x38    // 器件的I2C从机地址
#define AHT20_I2C_IDX 1        // 模块的I2C总线号
#define AHT20_I2C_SPEED 100000 // 100KHz
#define I2C_MASTER_ADDR 0x0
/* io，与 SHT20/AP3216C 时代共用同一对焊盘 */
#define I2C_SCL_MASTER_PIN 16
#define I2C_SDA_MASTER_PIN 15
#define CONFIG_PIN_MODE 2

/* 软复位后需等 20ms、校准命令后需等 10ms、一次测量最长 80ms，取手册最大值 */
#define AHT20_STARTUP_TIME_MS 20
#define AHT20_CALIBRATION_TIME_MS 40
#define AHT20_MEASURE_TIME_MS 80

/*
 * 上电后第一次调用：读状态字，忙或 CAL 未使能就软复位 + 重新校准。
 * 之后每次进主循环前也要调一次，成本是 3 次 I2C 事务，可接受。
 */
errcode_t AHT20_Init(void);

/* 触发一次测量并读回结果。temp 单位摄氏度，humi 单位 %RH */
errcode_t AHT20_ReadData(float *temp, float *humi);

#endif // !HAL_BSP_AHT20_H
