/*
 * Copyright (c) 2024 iSoftStone Education Co., Ltd.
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

#include <stdio.h>
#include <stdbool.h>

#include "los_task.h"
#include "ohos_init.h"
#include "cmsis_os.h"
#include "config_network.h"
#include "smart_desk.h"
#include "smart_desk_event.h"
#include "k230d_comm.h"
#include "stm32_i2c.h"
#include "iot.h"
#include "lcd.h"
#include "picture.h"
#include "adc_key.h"
#include "drv_lift.h"
#include "drv_light.h"
#include "drv_fan.h"
#include "drv_mq2.h"
#include "drv_beep.h"
#include "drv_vl53l1x.h"
#include <iot_errno.h>

/* K230D 视觉全局变量 (k230d_comm.c) */
extern volatile float k230d_score;
extern volatile float k230d_pitch;
/* K230D 坐姿名 (smart_desk.c) */
extern char k230d_posture[16];
/* sitting / fan getter (smart_desk.c) */
extern int get_sitting_seconds(void);
extern int get_fan_mode(void);

#define ROUTE_SSID      "MY_SW"          // WiFi账号
#define ROUTE_PASSWORD "12345678"       // WiFi密码

#define MSG_QUEUE_LENGTH                                16
#define BUFFER_LEN                                      50


/***************************************************************
 * 函数名称: iot_thread
 * 说    明: iot线程
 * 参    数: 无
 * 返 回 值: 无
 ***************************************************************/
void iot_thread(void *args) {
  uint8_t mac_address[12] = {0x00, 0xdc, 0xb6, 0x90, 0x01, 0x00,0};

  char ssid[32]=ROUTE_SSID;
  char password[32]=ROUTE_PASSWORD;
  char mac_addr[32]={0};

  FlashDeinit();
  FlashInit();

  VendorSet(VENDOR_ID_WIFI_MODE, "STA", 3); // 配置为Wifi STA模式
  VendorSet(VENDOR_ID_MAC, mac_address, 6); // 多人同时做该实验，请修改各自不同的WiFi MAC地址
  VendorSet(VENDOR_ID_WIFI_ROUTE_SSID, ssid, sizeof(ssid));
  VendorSet(VENDOR_ID_WIFI_ROUTE_PASSWD, password,sizeof(password));

reconnect:
  SetWifiModeOff();
  int ret = SetWifiModeOn();
  if(ret != 0){
    printf("wifi connect failed,please check wifi config and the AP!\n");
    return;
  }
  mqtt_init();

  while (1) {
    if (!wait_message()) {
      goto reconnect;
    }
    LOS_Msleep(1);
  }
}


/***************************************************************
 * 函数名称: smart_desk_thread
 * 说    明: 智能书桌主线程
 * 参    数: 无
 * 返 回 值: 无
 ***************************************************************/
void smart_desk_thread(void *arg)
{
    double *data_ptr = NULL;

    double illumination_range = 50.0;
    double temperature_range = 35.0;
    double humidity_range = 80.0;

    e_iot_data iot_data = {0};

    //printf("[DEBUG] smart_desk_thread: start\n");

    /* 关断所有 VL53L1X (避免 I2C 总线冲突) */
    vl53l1x_xshut_early_init();

    i2c_dev_init();
    //printf("[DEBUG] smart_desk_thread: i2c_dev_init done\n");
    
    lcd_dev_init();
    //printf("[DEBUG] smart_desk_thread: lcd_dev_init done\n");
    
    lift_dev_init();
    //printf("[DEBUG] smart_desk_thread: lift_dev_init done\n");

    light_dev_init();
    //printf("[DEBUG] smart_desk_thread: light_dev_init done\n");

    fan_dev_init();
    //printf("[DEBUG] smart_desk_thread: fan_dev_init done\n");

    mq2_dev_init();
    mq2_ppm_calibration();
    //printf("[DEBUG] smart_desk_thread: mq2_init done\n");

    beep_dev_init();
    //printf("[DEBUG] smart_desk_thread: beep_init done\n");

    vl53l1x_init_all();
    //printf("[DEBUG] smart_desk_thread: vl53l1x done\n");

    // lcd_load_ui();
    lcd_show_ui();
    //printf("[DEBUG] smart_desk_thread: lcd_show_ui done, entering loop\n");

    while(1)
    {
        //printf("[DEBUG] smart_desk_thread: loop iteration\n");
        
        event_info_t event_info = {0};
        //等待事件触发,如有触发,则立即处理对应事件,如未等到,则执行默认的代码逻辑,更新屏幕
        //printf("[DEBUG] smart_desk_thread: calling smart_desk_event_wait...\n");
        int ret = smart_desk_event_wait(&event_info,1000);
        //printf("[DEBUG] smart_desk_thread: smart_desk_event_wait done, ret=%d\n", ret);
        
        if(ret == LOS_OK){
            //收到指令
            printf("event recv %d ,%d\n",event_info.event,event_info.data.iot_data);
            switch (event_info.event)
            {
                case event_key_press:
                    smart_desk_key_process(event_info.data.key_no);
                    
                    break;
                case event_iot_cmd:
                    smart_desk_iot_cmd_process(event_info.data.iot_data);
                    break;
                case event_k230d_cmd:
                    smart_desk_k230d_cmd_process(event_info.data.k230d_data);
                    break;
                case event_su03t:
                    smart_desk_su03t_cmd_process(event_info.data.su03t_data);
                    break;
                case event_k230d_vision:
                    smart_desk_vision_process(event_info.data.vision_code);
                    break;
               default:break;
            }

        }

        double temp,humi,lum;

        //printf("[DEBUG] smart_desk_thread: reading sensors...\n");
        sht30_read_data(&temp,&humi);
        //printf("[DEBUG] smart_desk_thread: sht30 done\n");
        bh1750_read_data(&lum);
        //printf("[DEBUG] smart_desk_thread: bh1750 done\n");

        lcd_set_illumination(lum);
        lcd_set_temperature(temp);
        lcd_set_humidity(humi);

        float smoke_ppm = get_mq2_ppm();
        smart_desk_alarm_check(smoke_ppm);

        int d1 = vl53l1x_read_mm(0x30);
        int d2 = vl53l1x_read_mm(0x31);
        int d3 = vl53l1x_read_mm(0x32);
        int d4 = vl53l1x_read_mm(0x33);
        printf("[VL53] F:%d L:%d R:%d D:%d mm\n", d1, d2, d3, d4);
        smart_desk_distance_check(d1, d2, d3, d4);

        static int mqtt_tick = 0;
        if (mqtt_is_connected() && (++mqtt_tick % 3 == 0))
        {
            iot_data.illumination    = lum;
            iot_data.temperature     = temp;
            iot_data.humidity        = humi;
            iot_data.light_state     = get_light_state();
            iot_data.motor_state     = get_lift_state();
            iot_data.smoke_ppm       = smoke_ppm;
            iot_data.seat_state      = (d1 > 0 && d1 < 800) ? 1 : 0;
            iot_data.desk_height     = d4;
            iot_data.sitting_minutes = get_sitting_seconds() / 60;
            iot_data.focus_score     = (int)k230d_score;
            iot_data.head_pitch      = k230d_pitch;
            iot_data.fan_state       = get_fan_state() ? 1 : 0;
            iot_data.fan_mode        = get_fan_mode();
            strncpy(iot_data.posture_name, k230d_posture, 15);
            send_msg_to_mqtt(&iot_data);

            lcd_set_network_state(true);
        }else{
            lcd_set_network_state(false);
        }

        /* 自动调光：有人时亮度随环境光自适应 */
        printf("[LIGHT] lum=%.0f presence=%d\r\n", lum, k230d_presence);
        if (k230d_presence) {
            if (lum < 100 && !get_light_state()) {
                light_set_state(true);
                lcd_set_light_state(true);
                printf("[AI] 光照%.0f → 开灯\r\n", lum);
            } else if (lum > 150 && get_light_state()) {
                light_set_state(false);
                lcd_set_light_state(false);
                printf("[AI] 光照%.0f → 关灯\r\n", lum);
            }
        }

        /* VL53L1X 恢复检测: 仅前方(d1)和下方(d4)离线才触发恢复
         * 左侧(d2)和右侧(d3)可能安装位置超出量程(>4m)返回-1，不触发恢复 */
        static int fail_count = 0;
        if (d1 < 0 || d4 < 0) {
            fail_count++;
            if (fail_count > 3) {
                printf("[VL53] Key sensor offline! Recovering...\n");
                vl53l1x_recover();
                fail_count = 0;
            }
        } else {
            fail_count = 0;
        }

        lcd_show_ui();
        k230d_send_sensor_data(temp, humi, lum);
        smart_desk_fan_check(temp);
        smart_desk_periodic_check();
        stm32_i2c_send_data(temp, humi, lum,
                            get_light_state(), get_motor_state(),
                            smoke_ppm, get_fan_state() ? 1 : 0,
                            d4, (d1 > 0 && d1 < 800) ? 1 : 0);
    }
}

/***************************************************************
 * 函数名称: device_read_thraed
 * 说    明: 设备读取线程
 * 参    数: 无
 * 返 回 值: 无
 ***************************************************************/
// void device_read_thraed(void *arg)
// {
//     double read_data[3] = {0};

//     i2c_dev_init();

//     while(1)
//     {
//         bh1750_read_data(&read_data[0]);
//         sht30_read_data(&read_data[1]);
//         LOS_QueueWrite(m_msg_queue, (void *)&read_data, sizeof(read_data), LOS_WAIT_FOREVER);
//         LOS_QueueWrite(m_su03_msg_queue, (void *)&read_data, sizeof(read_data), LOS_WAIT_FOREVER);
//         LOS_Msleep(500);
//     }
// }

/***************************************************************
 * 函数名称: iot_smart_home_example
 * 说    明: 开机自启动调用函数
 * 参    数: 无
 * 返 回 值: 无
 ***************************************************************/
void iot_smart_desk_example()
{
    unsigned int thread_id_1;
    unsigned int thread_id_2;
    unsigned int thread_id_3;
    TSK_INIT_PARAM_S task_1 = {0};
    TSK_INIT_PARAM_S task_2 = {0};
    TSK_INIT_PARAM_S task_3 = {0};
    unsigned int ret = LOS_OK;

    printf("\n===== Smart Desk FW v2.0 [%s %s] =====\n", __DATE__, __TIME__);
    smart_desk_event_init();
    

    task_1.pfnTaskEntry = (TSK_ENTRY_FUNC)smart_desk_thread;
    task_1.uwStackSize = 4096;
    task_1.pcName = "smart desk thread";
    task_1.usTaskPrio = 24;
    
    ret = LOS_TaskCreate(&thread_id_1, &task_1);
    if (ret != LOS_OK)
    {
        printf("Falied to create task ret:0x%x\n", ret);
        return;
    }

    task_2.pfnTaskEntry = (TSK_ENTRY_FUNC)adc_key_thread;
    task_2.uwStackSize = 2048;
    task_2.pcName = "key thread";
    task_2.usTaskPrio = 24;
    ret = LOS_TaskCreate(&thread_id_2, &task_2);
    if (ret != LOS_OK)
    {
        printf("Falied to create task ret:0x%x\n", ret);
        return;
    }

    task_3.pfnTaskEntry = (TSK_ENTRY_FUNC)iot_thread;
    task_3.uwStackSize = 20480*5;
    task_3.pcName = "iot thread";
    task_3.usTaskPrio = 24;
    ret = LOS_TaskCreate(&thread_id_3, &task_3);
    if (ret != LOS_OK)
    {
        printf("Falied to create task ret:0x%x\n", ret);
        return;
    }
    
    k230d_comm_init();
}

APP_FEATURE_INIT(iot_smart_desk_example);
