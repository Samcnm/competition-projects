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

#include "smart_desk.h"
#include "smart_desk_event.h"

#include <stdio.h>
#include <stdbool.h>

#include "iot_errno.h"

#include "iot_pwm.h"
#include "iot_gpio.h"
#include "k230d_comm.h"
#include "su_03t.h"
#include "iot.h"
#include "lcd.h"
#include "picture.h"
#include "adc_key.h"
#include "components.h"
#include "lcd.h"
#include "string.h"
#include "drv_lift.h"
#include "drv_fan.h"
#include "drv_mq2.h"
#include "drv_beep.h"
#include "stm32_i2c.h"

static bool auto_state = false;
static bool network_state = false;
int motor_state = 0;  // 0: Stop, 1: Rise, 2: Down

/* ── 风扇状态 ── */
#define FAN_AUTO       0
#define FAN_MANUAL_ON  1
#define FAN_MANUAL_OFF 2
static int  fan_mode = FAN_AUTO;       /* 当前模式 */
static bool fan_manual_last = false;   /* 上一次手动时的风扇开关状态 */
static bool g_alarm_active = false;    /* 报警状态（fan_check/temp_check需检查）*/

void light_menu_entry(lcd_menu_t *menu);
void lift_menu_entry(lcd_menu_t *menu);

/* 升降菜单数据初始化 */
lcd_menu_t lift_menu={
    .img={
        .img=img_fan_off,
        .height=64,
        .width=64,
    },
    .is_selected=false,
    .text={
        .fc=LCD_MAGENTA,
        .bc=LCD_WHITE,
        .font_size=24,
        .name="电机关",
    },
    .enterFunc=lift_menu_entry,
    .exitFunc=NULL,
    .base_x=94,
    .base_y=63,
 
};

/* 照明灯菜单数据初始化 */
lcd_menu_t light_menu={
    .img={
        .img=img_light_off,
        .height=64,
        .width=64,
    },
    .is_selected=false,
    .text={
        .fc=LCD_MAGENTA,
        .bc=LCD_WHITE,
        .font_size=24,
        .name="灯光关",
    },
    .base_x=15,
    .base_y=64,
    .enterFunc=light_menu_entry,
    .exitFunc=NULL,
};

/* 温度面板数据初始化 */
lcd_display_board_t temp_db={
    .img={
        .img=img_temp_normal,
        .height=48,
        .width=48,
    },
    .text={
        .fc=LCD_MAGENTA,
        .bc=LCD_WHITE,
        .font_size=24,
        .name="25.5℃",
    },
    .base_x=180,
    .base_y=64,
};

/* 湿度面板数据初始化 */
lcd_display_board_t humi_db={
    .img={
        .img=img_humi,
        .height=48,
        .width=48,
    },
    .text={
        .fc=LCD_MAGENTA,
        .bc=LCD_WHITE,
        .font_size=24,
        .name="25.5%",
    },
    .base_x=180,
    .base_y=120,
};

/* 亮度面板数据初始化 */
lcd_display_board_t lum_db={
    .img={
        .img=img_lum,
        .height=48,
        .width=48,
    },
    .text={
        .fc=LCD_MAGENTA,
        .bc=LCD_WHITE,
        .font_size=24,
        .name="1234Lx",
    },
    .base_x=180,
    .base_y=174,
};

/* 所有面板集合数组，方便遍历刷新 */
lcd_display_board_t *lcd_dbs[] ={&temp_db,&humi_db,&lum_db};
/* 所有菜单集合数组，方便遍历刷新 */
lcd_menu_t *lcd_menus[] = {&light_menu,&lift_menu};
/* 菜单总数量 */
static int lcd_menu_number =  sizeof(lcd_menus)/sizeof(lcd_menu_t *);
/* 菜单当前选中索引（数组下标） */
static int menu_select_index = 0;

/**
 * @brief 菜单左移切换，处理边界限制
 */
void lcd_menu_selected_move_left()
{
    if(menu_select_index > 0){
        menu_select_index--;
    }
}

/**
 * @brief 菜单右移切换，处理边界限制
 */
void lcd_menu_selected_move_right()
{
    if(menu_select_index < lcd_menu_number - 1){
        menu_select_index++;
    }
}

/**
 * @brief 照明灯菜单确认按键处理
 * 
 * @param menu 菜单结构体指针
 */
void light_menu_entry(lcd_menu_t *menu)
{
    int light_state = get_light_state();
    if(light_state)
    {
        light_set_state(false);
        lcd_set_light_state(false);
    }else{
        light_set_state(true);
        lcd_set_light_state(true);
    }
}

/**
 * @brief 升降菜单确认按键处理
 * 
 * @param menu 菜单结构体指针
 */
void lift_menu_entry(lcd_menu_t *menu)
{
    motor_state = (motor_state + 1) % 3;
    
    if(motor_state == 0)
    {
        lift_set_state(LIFT_STOP);
        strcpy(lift_menu.text.name, "电机关");
        lift_menu.img.img = img_fan_off;
    }
    else if(motor_state == 1)
    {
        lift_set_state(LIFT_RISE);
        strcpy(lift_menu.text.name, "电机升");
        lift_menu.img.img = img_fan_on;
    }
    else if(motor_state == 2)
    {
        lift_set_state(LIFT_DOWN);
        strcpy(lift_menu.text.name, "电机降");
        lift_menu.img.img = img_fan_on;
    }
}

/***************************************************************
* 函数名称: lcd_dev_init
* 功能描述: LCD硬件初始化，失败重试3次
* 参    数: 无
* 返 回 值: 无
***************************************************************/
void lcd_dev_init(void)
{
    int retry = 0;
    unsigned int ret = IOT_FAILURE;

    while (ret != IOT_SUCCESS && retry < 3) {
        ret = lcd_init();
        if (ret != IOT_SUCCESS) {
            retry++;
            printf("[LCD] Init failed (attempt %d/3), retrying...\n", retry);
            LOS_Msleep(200);
        }
    }

    if (ret == IOT_SUCCESS) {
        lcd_fill(0, 0, LCD_W, LCD_H, LCD_WHITE);
        printf("[LCD] Init OK\n");
    } else {
        printf("[LCD] Init FAILED after 3 retries! Screen will be blank.\n");
    }
}

/**
 * @brief 按键事件处理函数
 * 
 * @param key_no 按键编号
 */
void smart_desk_key_process(int key_no)
{
    printf("smart_desk_key_process:%d\n",key_no);
    if(key_no == KEY_UP){
        smart_desk_fan_key_toggle();
    }else if(key_no == KEY_DOWN){
        lcd_menu_entry(lcd_menus[menu_select_index]);

    }else if(key_no == KEY_LEFT){
        lcd_menu_selected_move_left();
    }else if(key_no == KEY_RIGHT){
        lcd_menu_selected_move_right();
    }
}

/**
 * @brief 物联网下发指令处理函数
 * 
 * @param iot_cmd 物联网指令码
 */
void smart_desk_iot_cmd_process(int iot_cmd)
{
    switch (iot_cmd)
    {
        case IOT_CMD_LIGHT_ON:
            light_set_state(true);
            lcd_set_light_state(true);
            break;
        case IOT_CMD_LIGHT_OFF:
            light_set_state(false);
            lcd_set_light_state(false);
            break;
        case IOT_CMD_LIFT_UP:
            lift_set_state(LIFT_RISE);
            strcpy(lift_menu.text.name, "电机升");
            lift_menu.img.img = img_fan_on;
            motor_state = 1;
            break;
        case IOT_CMD_LIFT_DOWN:
            lift_set_state(LIFT_DOWN);
            strcpy(lift_menu.text.name, "电机降");
            lift_menu.img.img = img_fan_on;
            motor_state = 2;
            break;
        case IOT_CMD_LIFT_STOP:
            lift_set_state(LIFT_STOP);
            strcpy(lift_menu.text.name, "电机关");
            lift_menu.img.img = img_fan_off;
            motor_state = 0;
            break;
        case IOT_CMD_FAN_AUTO:
            fan_mode = FAN_AUTO;
            printf("[IOT] Fan -> AUTO\n");
            break;
        case IOT_CMD_FAN_MANUAL_ON:
            fan_mode = FAN_MANUAL_ON;
            fan_set_state(true);
            printf("[IOT] Fan -> MANUAL ON\n");
            break;
        case IOT_CMD_FAN_MANUAL_OFF:
            fan_mode = FAN_MANUAL_OFF;
            fan_set_state(false);
            printf("[IOT] Fan -> MANUAL OFF\n");
            break;
        case IOT_CMD_BEEP_SILENCE:
            beep_alarm_off();
            break;
        case IOT_CMD_AUTO_ON:
            auto_state = true;
            fan_mode = FAN_AUTO;
            printf("[IOT] Auto mode -> ON (light+fan auto)\n");
            break;
        case IOT_CMD_AUTO_OFF:
            auto_state = false;
            fan_mode = FAN_MANUAL_OFF;
            fan_set_state(false);
            printf("[IOT] Auto mode -> OFF\n");
            break;
        case IOT_CMD_AUTO_LIGHT_ON:
            auto_state = true;
            printf("[IOT] Auto light -> ON\n");
            break;
        case IOT_CMD_AUTO_LIGHT_OFF:
            auto_state = false;
            printf("[IOT] Auto light -> OFF\n");
            break;
        case IOT_CMD_AUTO_FAN_ON:
            fan_mode = FAN_AUTO;
            printf("[IOT] Auto fan -> ON (AUTO mode)\n");
            break;
        case IOT_CMD_AUTO_FAN_OFF:
            fan_mode = FAN_MANUAL_OFF;
            fan_set_state(false);
            printf("[IOT] Auto fan -> OFF\n");
            break;
        case IOT_CMD_SET_FAN_TEMP:
        case IOT_CMD_SET_SMOKE_ALARM:
        case IOT_CMD_SET_SEDENTARY:
            /* 这些命令在 iot.c 回调中直接调用 setter 函数，不经过这里 */
            printf("[IOT] cmd %d (handled in iot.c callback)\n", iot_cmd);
            break;
    }
}

/**
 * @brief K230D AI协处理器指令处理函数
 *
 * @param k230d_cmd K230D指令码
 */
void smart_desk_k230d_cmd_process(int k230d_cmd)
{
    switch (k230d_cmd)
    {
        case K230D_CMD_LIGHT_ON:
            light_set_state(true);
            lcd_set_light_state(true);
            break;
        case K230D_CMD_LIGHT_OFF:
            light_set_state(false);
            lcd_set_light_state(false);
            break;
        case K230D_CMD_LIFT_UP:
            lift_set_state(LIFT_RISE);
            strcpy(lift_menu.text.name, "电机升");
            lift_menu.img.img = img_fan_on;
            motor_state = 1;
            break;
        case K230D_CMD_LIFT_DOWN:
            lift_set_state(LIFT_DOWN);
            strcpy(lift_menu.text.name, "电机降");
            lift_menu.img.img = img_fan_on;
            motor_state = 2;
            break;
        case K230D_CMD_LIFT_STOP:
            lift_set_state(LIFT_STOP);
            strcpy(lift_menu.text.name, "电机关");
            lift_menu.img.img = img_fan_off;
            motor_state = 0;
            break;
        case K230D_CMD_GET_SENSORS:
            break;
        default:
            break;
    }
}

/**
 * @brief SU-03T 语音模块指令处理
 */
void smart_desk_su03t_cmd_process(int su03t_cmd)
{
    switch (su03t_cmd)
    {
        case wakeup_uni:
            printf("[SU-03T] 唤醒: 星砚星砚\n");
            break;

        case light_state_on:
            light_set_state(true);
            lcd_set_light_state(true);
            break;
        case light_state_off:
            light_set_state(false);
            lcd_set_light_state(false);
            break;

        case motor_up:
            lift_set_state(LIFT_RISE);
            strcpy(lift_menu.text.name, "电机升");
            lift_menu.img.img = img_fan_on;
            motor_state = 1;
            break;
        case motor_down:
            lift_set_state(LIFT_DOWN);
            strcpy(lift_menu.text.name, "电机降");
            lift_menu.img.img = img_fan_on;
            motor_state = 2;
            break;
        case motor_off:
            lift_set_state(LIFT_STOP);
            strcpy(lift_menu.text.name, "电机关");
            lift_menu.img.img = img_fan_off;
            motor_state = 0;
            break;

        case temperature_get:
        {
            double temp, humi;
            sht30_read_data(&temp, &humi);
            su03t_send_double_msg(1, temp);
        }
            break;
        case humidity_get:
        {
            double temp, humi;
            sht30_read_data(&temp, &humi);
            su03t_send_double_msg(2, humi);
        }
            break;
        case illumination_get:
        {
            double lum;
            bh1750_read_data(&lum);
            su03t_send_double_msg(3, lum);
        }
            break;

        case smoke_alarm:
        {
            float ppm = get_mq2_ppm();
            su03t_send_double_msg(4, (double)ppm);
            printf("[SU-03T] 播报: 检测到烟雾 %.0f ppm, 请注意安全!\n",
                   (double)ppm);
        }
            break;

        case sedentary_alarm:
            su03t_send_double_msg(5, 1.0);
            printf("[SU-03T] 播报: 久坐伤身, 站起来活动两分钟吧!\n");
            break;

        case posture_alarm:
            su03t_send_double_msg(6, 1.0);
            printf("[SU-03T] 播报: 坐姿不良, 请调整坐姿!\n");
            break;

        default:
            break;
    }
}

/***************************************************************
* 函数名称: lcd_show_ui
* 功能描述: 刷新LCD主界面UI
* 参    数: 无
* 返 回 值: 无
***************************************************************/
void lcd_show_ui(void)
{
    // 主界面标题
    lcd_show_chinese(48, 0, "星砚智能书桌", LCD_RED, LCD_WHITE, 32, 0);
    // 网络状态图标
    lcd_show_picture(280, 0, 32, 32, network_state? img_wifi_on : img_wifi_off);

    // 菜单选中状态更新 & 绘制菜单、传感器面板
    lcd_menu_update(lcd_menus ,lcd_menu_number,menu_select_index);
    lcd_menu_show(lcd_menus ,  lcd_menu_number);
    lcd_db_show(lcd_dbs, sizeof(lcd_dbs)/sizeof(lcd_display_board_t *));

    // 底部LOGO
    lcd_show_picture(0,176,177,58, img_logo);
}

/***************************************************************
* 函数名称: lcd_set_temperature
* 功能描述: 更新LCD温度显示，区分正常/高温状态
* 参    数: double temperature 温度数值
* 返 回 值: 无
***************************************************************/
void lcd_set_temperature(double temperature)
{
    sprintf(temp_db.text.name, "%.1f℃ ", temperature);
    /* 区分高温与正常温度状态 */
    if(temperature > 30)
    {
        temp_db.text.fc = LCD_RED;
        temp_db.img.img = img_temp_high;
    }
    else
    {
       temp_db.text.fc = LCD_MAGENTA;
       temp_db.img.img = img_temp_normal;
    }
}

/***************************************************************
* 函数名称: lcd_set_humidity
* 功能描述: 更新LCD湿度显示
* 参    数: double humidity 湿度数值
* 返 回 值: 无
***************************************************************/
void lcd_set_humidity(double humidity)
{
    sprintf(humi_db.text.name, "%.1f%% ", humidity);
}

/***************************************************************
* 函数名称: lcd_set_illumination
* 功能描述: 更新LCD光照亮度显示
* 参    数: double illumination 光照数值
* 返 回 值: 无
***************************************************************/
void lcd_set_illumination(double illumination)
{
    sprintf(lum_db.text.name, "%.1fLx ", illumination);
}

/**
 * @brief 设置网络状态标志
 * @param state 网络状态 0/1
 */
void lcd_set_network_state(int state){
    network_state = state;
}

/***************************************************************
* 函数名称: lcd_set_light_state
* 功能描述: 更新灯光状态界面显示
* 参    数: bool state true:开启 false:关闭
* 返 回 值: 无
***************************************************************/
void lcd_set_light_state(bool state)
{
    strcpy(light_menu.text.name,state? "灯光开" :"灯光关");
    light_menu.img.img = state? img_light_on : img_light_off;
}

/***************************************************************
* 函数名称: lcd_set_motor_state
* 功能描述: 更新升降电机状态界面显示
* 参    数: bool state true:上升 false:下降
* 返 回 值: 无
***************************************************************/
void lcd_set_motor_state(bool state)
{
    strcpy(lift_menu.text.name,state? "电机升" :"电机降");
    lift_menu.img.img = state? img_fan_on : img_fan_off;
}

/***************************************************************
* 函数名称: lcd_set_auto_state
* 功能描述: 更新自动模式状态界面显示
* 参    数: bool state true:开启 false:关闭
* 返 回 值: 无
***************************************************************/
void lcd_set_auto_state(bool state)
{
    if (state)
    {
        lcd_show_chinese(77, 204, "开启", LCD_RED, LCD_WHITE, 24, 0);
    }
    else
    {
        lcd_show_chinese(77, 204, "关闭", LCD_RED, LCD_WHITE, 24, 0);
    }
}

int get_motor_state(void)
{
    return motor_state;
}

/* ========== K230D 视觉数据处理（4大功能） ========== */

static int  absence_count  = 0;
static int  posture_warn   = 0;
static int  score_low_cnt  = 0;
static int  gesture_last   = 0;

void smart_desk_vision_process(int code)
{
    switch (code) {

    /* ─── 功能1: 人来灯亮 / 人走灯灭 ─── */
    case VISION_PRESENCE:
        printf("[AI] p=%d cnt=%d\r\n", k230d_presence, absence_count);
        if (k230d_presence) {
            if (absence_count > 0) absence_count--;
            if (absence_count == 0 && !get_light_state()) {
                light_set_state(true);
                lcd_set_light_state(true);
                printf("[AI] 检测到人 → 开灯\r\n");
            }
        } else {
            absence_count++;
            if (absence_count > 30 && get_light_state()) {
                light_set_state(false);
                lcd_set_light_state(false);
                printf("[AI] 无人 → 关灯\r\n");
                absence_count = 0;
            }
        }
        break;

    /* ─── 功能2: 专注度自适应光照 + 功能4: 坐姿检测 ─── */
    case VISION_POSTURE:
        /* 专注度：低分时补光 */
        if (k230d_score < 30) {
            score_low_cnt++;
            if (score_low_cnt > 15) {   /* ~3秒 */
                /* 开灯/调亮（当前简化为开灯） */
                if (!get_light_state()) {
                    light_set_state(true);
                    lcd_set_light_state(true);
                    printf("[AI] 专注度低(%.0f) → 自动补光\n", k230d_score);
                }
                score_low_cnt = 0;
            }
        } else {
            score_low_cnt = 0;
        }

        /* 坐姿：低头提醒 */
        if (k230d_pitch > 25.0f) {
            posture_warn++;
            if (posture_warn > 25) {
                printf("[AI] 低头警告 pitch=%.0f 请抬头!\n", k230d_pitch);
                posture_warn = 0;
            }
        } else {
            posture_warn = 0;
        }
        break;

    /* ─── 功能4: K230D 异常报警 ─── */
    case VISION_ALERT:
        printf("[AI] ALERT: %s (level %d)\n", k230d_alert_type, k230d_alert_level);
        if (k230d_alert_level >= 1) {  /* medium+ */
            beep_alarm_on();
            /* 通过事件队列触发 SU-03T 报警 */
            event_info_t ev = {0};
            ev.event = event_su03t;
            if (strcmp(k230d_alert_type, "slouch") == 0)
                ev.data.su03t_data = (int)posture_alarm;
            else
                ev.data.su03t_data = (int)sedentary_alarm;
            smart_desk_event_send(&ev);
            beep_alarm_off();
        }
        break;

    /* ─── 功能3: 手势控制桌面升降 ─── */
    case VISION_GESTURE:
        if (k230d_gesture != gesture_last && k230d_gesture == 1) {
            gesture_last = 1;
            printf("[AI] 手势: ");
            if (motor_state == 0) {
                lift_set_state(LIFT_RISE);
                strcpy(lift_menu.text.name, "电机升");
                lift_menu.img.img = img_fan_on;
                motor_state = 1;
                printf("上升\n");
            } else {
                lift_set_state(LIFT_STOP);
                strcpy(lift_menu.text.name, "电机关");
                lift_menu.img.img = img_fan_off;
                motor_state = 0;
                printf("停止\n");
            }
        }
        if (k230d_gesture == 0) gesture_last = 0;  /* 无手势时复位 */
        break;

    default:
        break;
    }
}

/* 主循环周期性调用（约每3秒） */
static int motor_timer = 0;
void smart_desk_periodic_check(void)
{
    /* 电机限时：运行超过 5 秒自动停止 */
    if (motor_state != 0) {
        motor_timer++;
        if (motor_timer > 2) {  /* ~6秒（每次~3秒timeout） */
            lift_set_state(LIFT_STOP);
            strcpy(lift_menu.text.name, "电机关");
            lift_menu.img.img = img_fan_off;
            motor_state = 0;
            motor_timer = 0;
            printf("[AI] 电机限时自动停止\r\n");
        }
    } else {
        motor_timer = 0;
    }
}

/* ========== 风扇控制 ========== */

static float g_fan_temp = 33.0f;
static float g_smoke_threshold = 500.0f;
static int   g_sedentary_time = 2700;

void iot_set_fan_temp(float v)          { g_fan_temp = v;
  printf("[IOT] Fan temp=%.0f\n", (double)v); }
void iot_set_smoke_threshold(float v)    { g_smoke_threshold = v;
  printf("[IOT] Smoke threshold=%.0f\n", (double)v); }
void iot_set_sedentary_time(int v)       { g_sedentary_time = v;
  printf("[IOT] Sedentary time=%ds\n", v); }
void iot_scene_mode(const char *s) {
    if (!strcmp(s,"STUDY"))  { light_set_state(true);  fan_mode=FAN_AUTO; }
    if (!strcmp(s,"READ"))   { light_set_state(true);  fan_mode=FAN_AUTO; }
    if (!strcmp(s,"REST"))   { light_set_state(false); fan_mode=FAN_MANUAL_OFF; fan_set_state(false); }
    printf("[IOT] Scene: %s\n", s);
}

/***************************************************************
* 函数名称: smart_desk_fan_key_toggle
* 说    明: KEY_UP 按键切换风扇模式
*           循环: AUTO → 手动开 → 手动关 → AUTO
***************************************************************/
void smart_desk_fan_key_toggle(void)
{
    switch (fan_mode) {
    case FAN_AUTO:
        fan_mode = FAN_MANUAL_ON;
        fan_set_state(true);
        printf("[FAN] 手动 → 开\n");
        break;
    case FAN_MANUAL_ON:
        fan_mode = FAN_MANUAL_OFF;
        fan_set_state(false);
        printf("[FAN] 手动 → 关\n");
        break;
    case FAN_MANUAL_OFF:
        fan_mode = FAN_AUTO;
        printf("[FAN] 恢复 → 自动模式\n");
        break;
    }
}

/***************************************************************
* 函数名称: smart_desk_fan_check
* 说    明: 温度自动控制风扇（每周期调用）
*           自动模式: temp > 35°C 开, 否则关
*           手动模式: 保持按键设定的状态不变
***************************************************************/
void smart_desk_fan_check(double temp)
{
    /* 报警状态下风扇由 alarm_check 控制，此处不干预 */
    if (g_alarm_active) return;

    if (fan_mode == FAN_AUTO) {
        if (temp > g_fan_temp && !get_fan_state()) {
            fan_set_state(true);
            printf("[FAN] 自动: 温度%.1f > %.0f°C → 开风扇\n",
                   temp, g_fan_temp);
        } else if (temp <= g_fan_temp && get_fan_state()) {
            fan_set_state(false);
            printf("[FAN] 自动: 温度%.1f ≤ %.0f°C → 关风扇\n",
                   temp, g_fan_temp);
        }
    }
    /* 手动模式下不干预 */
}

/* ========== 烟雾报警 ========== */

#define ALARM_DEBOUNCE_ON   1     /* 超阈值触发次数（即时响应）*/
#define ALARM_DEBOUNCE_OFF  3     /* 低于阈值解除次数（防传感器恢复期抖动）*/
#define ALARM_HYSTERESIS    0.7f  /* 解除回滞: ppm 需降至阈值的 70% 以下才解除 */

/***************************************************************
* 函数名称: smart_desk_alarm_check
* 说    明: 检测烟雾浓度，超阈值触发蜂鸣器+风扇排风+语音三报警
*           触发: 1次超阈值立即触发
*           解除: 连续3次低于阈值*0.7(回滞)才解除
***************************************************************/
void smart_desk_alarm_check(float ppm)
{
    static int over_count  = 0;
    static int under_count = 0;

    if (ppm > g_smoke_threshold) {
        over_count++;
        under_count = 0;
        if (over_count >= ALARM_DEBOUNCE_ON && !g_alarm_active) {
            g_alarm_active = true;
            beep_alarm_on();
            fan_set_state(true);   /* 报警时自动排风 */
            /* 通过事件队列触发 SU-03T 语音播报 */
            event_info_t ev = {0};
            ev.event = event_su03t;
            ev.data.su03t_data = (int)smoke_alarm;
            smart_desk_event_send(&ev);
            printf("[ALARM] 烟雾%.0fppm > %.0f → 触发报警!\n",
                   (double)ppm, (double)g_smoke_threshold);
        }
    } else if (ppm < g_smoke_threshold * ALARM_HYSTERESIS) {
        /* 只有降到阈值 70% 以下才开始计数解除（避免传感器恢复期反复触发）*/
        under_count++;
        over_count = 0;
        if (under_count >= ALARM_DEBOUNCE_OFF && g_alarm_active) {
            g_alarm_active = false;
            beep_alarm_off();
            /* 恢复报警前的风扇状态，而非强制关闭 */
            if (fan_mode == FAN_MANUAL_ON) {
                fan_set_state(true);   /* 用户手动开的 → 保持开 */
            } else if (fan_mode == FAN_AUTO) {
                /* 自动模式: 让下一轮 fan_check 根据温度决定 */
            } else {
                fan_set_state(false);  /* 手动关 / 其他 → 关 */
            }
            printf("[ALARM] 烟雾%.0fppm ≤ %.0f → 解除报警\n",
                   (double)ppm, (double)(g_smoke_threshold * ALARM_HYSTERESIS));
        }
    } else {
        /* 在回滞区间内（阈值70%~100%）：不触发也不解除，保持当前状态 */
        over_count = 0;
        under_count = 0;
    }

    /* 实时打印浓度 + 报警状态 */
    printf("[MQ2] 烟雾: %.0f ppm 阈值:%.0f 报警:%s 超限:%d 安全:%d\n",
           (double)ppm, (double)g_smoke_threshold,
           g_alarm_active ? "ON" : "OFF", over_count, under_count);
}

/* ========== VL53L1X 四路测距业务逻辑 ========== */

#define SEAT_THRESHOLD     800     /* 就座判定阈值 (mm), < 800mm(80cm) = 有人 */
#define LEAVE_THRESHOLD    1000    /* 离座判定阈值 (mm), > 1000 = 无人 */
#define LEAVE_DEBOUNCE     5       /* 连续超阈值次数才判定离座 */
#define POSTURE_DIFF       150     /* 左右差值阈值 (mm), > 150 = 坐姿不良 */
#define POSTURE_DEBOUNCE   3       /* 连续检测次数才触发提醒 */
#define POSTURE_COOLDOWN   10

#define SEDENTARY_LEAVE    120     /* 离座归零时间 (秒), 2分钟 */
#define SEDENTARY_COOLDOWN 900     /* 提醒后冷却 (秒), 15分钟 */

/* ── 久坐计时器状态 ── */
static int  seat_state        = 0;   /* 0=离座, 1=就座 */
static int  sitting_seconds   = 0;   /* 累计就座时间 (秒) */
static int  away_seconds      = 0;   /* 离座时间 (秒) */
static int  sedentary_reminded = 0;  /* 是否已提醒过 */
static int  sedentary_cool    = 0;   /* 提醒后冷却倒计时 (秒) */

/* ── 坐姿检测状态 ── */
static int  posture_bad_count = 0;   /* 连续不良次数 */
static int  posture_cooldown  = 0;   /* 语音冷却计数 */
static int  beep_timer        = 0;   /* 蜂鸣器响铃计时 */

/* 供外部读取的 getter 函数 */
int  get_sitting_seconds(void) { return sitting_seconds; }
int  get_fan_mode(void)        { return fan_mode; }
char k230d_posture[16] = "Normal";   /* K230D 坐姿名 */

/***************************************************************
* 函数名称: smart_desk_distance_check
* 说    明: 处理四路 VL53L1X 测距数据
*           就座检测 + 久坐提醒 + 坐姿检测 + 升降安全
***************************************************************/
void smart_desk_distance_check(int d_front, int d_left,
                                int d_right, int d_down)
{
    /* ══ 就座检测 (VL#1 前方) ══ */
    if (d_front > 0 && d_front < SEAT_THRESHOLD) {
        /* 检测到人 */
        if (seat_state == 0) {
            /* 刚就座: 判断离座时间是否超过 2 分钟 */
            if (away_seconds >= SEDENTARY_LEAVE) {
                sitting_seconds = 0;
                sedentary_reminded = 0;  /* 长时间离开后重置提醒标志 */
                printf("[SEAT] 久坐计时归零, 重新开始\n");
            } else {
                printf("[SEAT] 短暂离开 %ds, 继续计时 (已坐 %ds)\n",
                       away_seconds, sitting_seconds);
            }
            away_seconds = 0;
        }
        seat_state = 1;

        /* 累加就座时间 (~3秒/次) */
        sitting_seconds += 3;

        /* 冷却倒计时（只在提醒后有效，不要覆盖为 0）*/
        if (sedentary_cool > 0) {
            sedentary_cool -= 3;
            if (sedentary_cool <= 0) {
                sedentary_reminded = 0;
                sitting_seconds = 0;
                printf("[SEAT] 冷却结束, 可再次提醒\n");
            }
        }

        /* 检查是否超过设定时间 */
        if (!sedentary_reminded && sitting_seconds >= g_sedentary_time) {
            printf("[SEAT] 久坐 %ds > %ds → 触发提醒!\n",
                   sitting_seconds, g_sedentary_time);

            /* 触发 SU-03T 语音提醒 */
            event_info_t ev = {0};
            ev.event = event_su03t;
            ev.data.su03t_data = (int)sedentary_alarm;
            smart_desk_event_send(&ev);

            sedentary_reminded = 1;
            sitting_seconds = 0;
            sedentary_cool  = SEDENTARY_COOLDOWN;
        }

    } else if (d_front > LEAVE_THRESHOLD || d_front <= 0) {
        /* 无人: 连续离座计时 */
        static int leave_count = 0;
        leave_count++;
        if (leave_count >= LEAVE_DEBOUNCE) {
            if (seat_state == 1) {
                away_seconds += (leave_count * 3);
                printf("[SEAT] 离座 %ds\n", away_seconds);
            }
            seat_state = 0;
            leave_count = 0;
        }
    }

    /* 离座时冷却也继续倒数 */
    if (seat_state == 0 && sedentary_cool > 0) {
        sedentary_cool -= 3;
        if (sedentary_cool <= 0) {
            sedentary_reminded = 0;
            printf("[SEAT] 冷却结束(离座), 可再次提醒\n");
        }
    }

    /* ══ 坐姿检测 (VL#2 左 + VL#3 右) ══ */
    if (seat_state && d_left > 0 && d_right > 0) {
        int diff = d_left - d_right;
        if (diff < 0) diff = -diff;

        if (diff > POSTURE_DIFF && posture_cooldown <= 0) {
            posture_bad_count++;
            if (posture_bad_count >= POSTURE_DEBOUNCE) {
                const char *side = (d_left > d_right) ? "右" : "左";
                printf("[POSTURE] 偏向%s %dmm → 提醒!\n", side, diff);

                event_info_t ev = {0};
                ev.event = event_su03t;
                ev.data.su03t_data = (int)posture_alarm;
                smart_desk_event_send(&ev);

                posture_bad_count  = 0;
                posture_cooldown   = POSTURE_COOLDOWN;
                beep_alarm_on();
                beep_timer = 1;  /* 下次循环关闭 (~3秒) */
            }
        } else {
            posture_bad_count = 0;
        }
    }
    if (posture_cooldown > 0) posture_cooldown--;

    /* 蜂鸣器计时: 1次循环 ≈ 3秒 */
    if (beep_timer > 0) {
        beep_timer--;
        if (beep_timer == 0) beep_alarm_off();
    }

    /* ══ WS2812 灯带 (通过 STM32 I2C) ══ */
    if (!seat_state)
        stm32_i2c_send_led(0, 0, 0);                       /* 无人: 灭 */
    else if (posture_cooldown > 0)
        stm32_i2c_send_led(30, 0, 0);                       /* 红闪 */
    else if (sedentary_reminded)
        stm32_i2c_send_led(0, 0, 50);                       /* 蓝呼吸 */
    else
        stm32_i2c_send_led(0, 30, 0);                       /* 正常: 绿 */

    /* ══ 升降安全 (VL#4 下方高度) ══ */
    if (d_down > 0 && get_motor_state() != 0) {
        if (d_down < 500 || d_down > 1200) {
            lift_set_state(LIFT_STOP);
            printf("[SAFETY] 桌面高度 %dmm 异常 → 急停!\n", d_down);
            beep_alarm_on();
            LOS_Msleep(500);
            beep_alarm_off();
        }
    }
}