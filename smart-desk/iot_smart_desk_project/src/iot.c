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
#include <stdlib.h>

#include "MQTTClient.h"
#include "cJSON.h"
#include "cmsis_os2.h"
#include "config_network.h"
#include "iot.h"
#include "los_task.h"
#include "ohos_init.h"
#include "smart_desk_event.h"


#include "iot_config.h"

#define PUBLISH_TOPIC "$oc/devices/" DEVICE_ID "/sys/properties/report"
#define SUBCRIB_TOPIC                                                          \
  "$oc/devices/" DEVICE_ID "/sys/commands/#" /// request_id={request_id}"
#define RESPONSE_TOPIC                                                         \
  "$oc/devices/" DEVICE_ID "/sys/commands/response" /// request_id={request_id}"

#define MAX_BUFFER_LENGTH 768
#define MAX_STRING_LENGTH 64

static unsigned char sendBuf[MAX_BUFFER_LENGTH];
static unsigned char readBuf[MAX_BUFFER_LENGTH];

Network network; 
MQTTClient client;

static char mqtt_devid[64]=DEVICE_ID;
static char mqtt_pwd[80]=MQTT_DEVICES_PWD;
static char mqtt_username[64]=DEVICE_ID;
static char mqtt_hostaddr[64]=HOST_ADDR;

static char publish_topic[128] = PUBLISH_TOPIC;
static char subcribe_topic[128] = SUBCRIB_TOPIC;
static char response_topic[128] = RESPONSE_TOPIC;

static unsigned int mqttConnectFlag = 0;

/* 风扇模式常量（与 smart_desk.c 保持一致）*/
#define FAN_AUTO       0
#define FAN_MANUAL_ON  1
#define FAN_MANUAL_OFF 2

extern bool lift_state;
extern bool light_state;
extern bool auto_state;

/***************************************************************
* 函数名称: send_msg_to_mqtt
* 说    明: 发送信息到iot
* 参    数: e_iot_data *iot_data：数据
* 返 回 值: 无
***************************************************************/
void send_msg_to_mqtt(e_iot_data *iot_data) {
  int rc;
  MQTTMessage message;
  char payload[MAX_BUFFER_LENGTH] = {0};
  char str[MAX_STRING_LENGTH] = {0};

  if (mqttConnectFlag == 0) {
    printf("mqtt not connect\n");
    return;
  }
  
  cJSON *root = cJSON_CreateObject();
  if (root != NULL) {
    cJSON *serv_arr = cJSON_AddArrayToObject(root, "services");
    cJSON *arr_item = cJSON_CreateObject();
    cJSON_AddStringToObject(arr_item, "service_id", "smartDesk");
    cJSON *pro_obj = cJSON_CreateObject();
    cJSON_AddItemToObject(arr_item, "properties", pro_obj);

    memset(str, 0, MAX_BUFFER_LENGTH);
    // 光照强度
    sprintf(str, "%5.2fLux", iot_data->illumination);
    cJSON_AddStringToObject(pro_obj, "illumination", str);
    // 温度
    sprintf(str, "%5.2f℃", iot_data->temperature);
    cJSON_AddStringToObject(pro_obj, "temperature", str);
    // 湿度
    sprintf(str, "%5.2f%%", iot_data->humidity);
    cJSON_AddStringToObject(pro_obj, "humidity", str);
    // 升降状态 (0=停止 1=上升 2=下降)
    if (iot_data->motor_state == 1) {
      cJSON_AddStringToObject(pro_obj, "liftStatus", "UP");
    } else if (iot_data->motor_state == 2) {
      cJSON_AddStringToObject(pro_obj, "liftStatus", "DOWN");
    } else {
      cJSON_AddStringToObject(pro_obj, "liftStatus", "STOP");
    }
    // 灯光状态
    if (iot_data->light_state == true) {
      cJSON_AddStringToObject(pro_obj, "lightStatus", "ON");
    } else {
      cJSON_AddStringToObject(pro_obj, "lightStatus", "OFF");
    }
    // 自动状态模式
    cJSON_AddStringToObject(pro_obj, "autoStatus", iot_data->auto_state ? "ON" : "OFF");

    // 烟雾浓度
    sprintf(str, "%.0f", (double)iot_data->smoke_ppm);
    cJSON_AddStringToObject(pro_obj, "smokePPM", str);

    // 就座状态
    cJSON_AddNumberToObject(pro_obj, "seatState", iot_data->seat_state);

    // 桌面高度
    cJSON_AddNumberToObject(pro_obj, "deskHeight", iot_data->desk_height);

    // 久坐分钟
    cJSON_AddNumberToObject(pro_obj, "sittingMinutes", iot_data->sitting_minutes);

    // 专注度
    cJSON_AddNumberToObject(pro_obj, "focusScore", iot_data->focus_score);

    // 坐姿
    cJSON_AddStringToObject(pro_obj, "postureState", iot_data->posture_name);

    // 低头角度
    sprintf(str, "%.1f", (double)iot_data->head_pitch);
    cJSON_AddStringToObject(pro_obj, "headPitch", str);

    // 风扇状态
    cJSON_AddStringToObject(pro_obj, "fanState", iot_data->fan_state ? "ON" : "OFF");

    // 风扇模式
    if (iot_data->fan_mode == FAN_AUTO)
      cJSON_AddStringToObject(pro_obj, "fanMode", "AUTO");
    else if (iot_data->fan_mode == FAN_MANUAL_ON)
      cJSON_AddStringToObject(pro_obj, "fanMode", "MANUAL_ON");
    else
      cJSON_AddStringToObject(pro_obj, "fanMode", "MANUAL_OFF");

    cJSON_AddItemToArray(serv_arr, arr_item);

    char *palyload_str = cJSON_PrintUnformatted(root);
    strcpy(payload, palyload_str);

    cJSON_free(palyload_str);
    cJSON_Delete(root);
  }

  message.qos = 0;
  message.retained = 0;
  message.payload = payload;
  message.payloadlen = strlen(payload);

  sprintf(publish_topic,"$oc/devices/%s/sys/properties/report",mqtt_devid);
  if ((rc = MQTTPublish(&client, publish_topic, &message)) != 0) {
    printf("Return code from MQTT publish is %d\n", rc);
    mqttConnectFlag = 0;
  } else {
    printf("mqtt publish success:%s\n", payload);
  }
}

/***************************************************************
* 函数名称: set_light_state
* 说    明: 设置灯状态
* 参    数: cJSON *root
* 返 回 值: 无
***************************************************************/
void set_light_state(cJSON *root) {
  cJSON *para_obj = NULL;
  cJSON *status_obj = NULL;
  char *value = NULL;

  event_info_t event={0};
  event.event=event_iot_cmd;

  para_obj = cJSON_GetObjectItem(root, "paras");
  status_obj = cJSON_GetObjectItem(para_obj, "onoff");
  if (status_obj != NULL) {
    value = cJSON_GetStringValue(status_obj);
    printf("[MQTT] light_control onoff='%s'\n", value);
    if (!strcmp(value, "ON")) {
      event.data.iot_data = IOT_CMD_LIGHT_ON;
    } else if (!strcmp(value, "OFF")) {
      event.data.iot_data = IOT_CMD_LIGHT_OFF;
    }
    smart_desk_event_send(&event);
  } else {
    printf("[MQTT] light_control: missing 'onoff' param!\n");
  }
}

/***************************************************************
* 函数名称: set_lift_state
* 说    明: 设置升降状态
* 参    数: cJSON *root
* 返 回 值: 无
***************************************************************/
void set_lift_state(cJSON *root) {
  cJSON *para_obj = NULL;
  cJSON *status_obj = NULL;
  char *value = NULL;

  event_info_t event={0};
  event.event=event_iot_cmd;

  para_obj = cJSON_GetObjectItem(root, "paras");
  status_obj = cJSON_GetObjectItem(para_obj, "onoff");
  if (status_obj != NULL) {
    value = cJSON_GetStringValue(status_obj);
    printf("[MQTT] lift_control onoff='%s'\n", value);
    if (!strcmp(value, "ON")) {
      event.data.iot_data = IOT_CMD_LIFT_UP;
    } else if (!strcmp(value, "DOWN")) {
      event.data.iot_data = IOT_CMD_LIFT_DOWN;
    } else {
      /* OFF / STOP / 未知 → 停止 */
      event.data.iot_data = IOT_CMD_LIFT_STOP;
    }
    smart_desk_event_send(&event);
  }
}

/***************************************************************
* 函数名称: set_auto_state
* 说    明: 设置自动模式状态
* 参    数: cJSON *root
* 返 回 值: 无
***************************************************************/
void set_auto_state(cJSON *root) {
  cJSON *para_obj = NULL;
  cJSON *status_obj = NULL;
  char *value = NULL;

  event_info_t event={0};
  event.event=event_iot_cmd;

  para_obj = cJSON_GetObjectItem(root, "paras");
  status_obj = cJSON_GetObjectItem(para_obj, "onoff");
  if (status_obj != NULL) {
    value = cJSON_GetStringValue(status_obj);
    printf("[MQTT] auto_control onoff='%s'\n", value);
    if (!strcmp(value, "ON")) {
      event.data.iot_data = IOT_CMD_AUTO_ON;
    } else if (!strcmp(value, "OFF")) {
      event.data.iot_data = IOT_CMD_AUTO_OFF;
    }
    smart_desk_event_send(&event);
  } else {
    printf("[MQTT] auto_control: missing 'onoff' param!\n");
  }
}

/***************************************************************
* 函数名称: mqtt_message_arrived
* 说    明: 接收mqtt数据
* 参    数: MessageData *data
* 返 回 值: 无
***************************************************************/
void mqtt_message_arrived(MessageData *data) {
  int rc;
  cJSON *root = NULL;
  cJSON *cmd_name = NULL;
  char *cmd_name_str = NULL;
  char *request_id_idx = NULL;
  char request_id[40] = {0};
  MQTTMessage message;
  char payload[MAX_BUFFER_LENGTH];
  
  char rsptopic[128] = {0};

  printf("Message arrived on topic %.*s: %.*s\n",
         data->topicName->lenstring.len, data->topicName->lenstring.data,
         data->message->payloadlen, data->message->payload);

  // get request id
  request_id_idx = strstr(data->topicName->lenstring.data, "request_id=");
  if (request_id_idx != NULL) {
    strncpy(request_id, request_id_idx + 11, 36);
    request_id[36] = '\0';
  } else {
    request_id[0] = '\0';
  }

  // create response topic + publish response
  sprintf(response_topic,"$oc/devices/%s/sys/commands/response",mqtt_devid);
  if (request_id[0] != '\0') {
    sprintf(rsptopic, "%s/request_id=%s", response_topic, request_id);
  } else {
    sprintf(rsptopic, "%s", response_topic);
  }

  message.qos = 0;
  message.retained = 0;
  message.payload = payload;
  sprintf(payload, "{ \
    \"result_code\": 0, \
    \"response_name\": \"COMMAND_RESPONSE\", \
    \"paras\": { \
        \"result\": \"success\" \
    } \
    }");
  message.payloadlen = strlen(payload);

  if ((rc = MQTTPublish(&client, rsptopic, &message)) != 0) {
    printf("Return code from MQTT publish is %d\n", rc);
    mqttConnectFlag = 0;
  }

  /*{"command_name":"cmd","paras":{"cmd_value":"1"},"service_id":"server"}*/
  root =
      cJSON_ParseWithLength(data->message->payload, data->message->payloadlen);
  if (root != NULL) {
    cmd_name = cJSON_GetObjectItem(root, "command_name");
    if (cmd_name != NULL) {
      cmd_name_str = cJSON_GetStringValue(cmd_name);
      if (!strcmp(cmd_name_str, "light_control")) {
        set_light_state(root);
      } else if (!strcmp(cmd_name_str, "lift_control")) {
        set_lift_state(root);
      } else if (!strcmp(cmd_name_str, "auto_control")) {
        set_auto_state(root);
      } else {
        /* 通用命令解析: paras.xxx → iot_data */
        printf("[MQTT] cmd='%s'\n", cmd_name_str);
        cJSON *para = cJSON_GetObjectItem(root, "paras");
        if (para) {
          event_info_t ev = {0}; ev.event = event_iot_cmd;
          if (!strcmp(cmd_name_str, "fan_control")) {
            cJSON *m = cJSON_GetObjectItem(para, "mode");
            if (m) {
              const char *mode_str = cJSON_GetStringValue(m);
              printf("[MQTT] fan_control mode='%s'\n", mode_str);
              if (!strcmp(mode_str, "AUTO")) {
                ev.data.iot_data = IOT_CMD_FAN_AUTO;
              } else if (!strcmp(mode_str, "MANUAL_ON") || !strcmp(mode_str, "ON")) {
                ev.data.iot_data = IOT_CMD_FAN_MANUAL_ON;
              } else {
                /* MANUAL_OFF / OFF / 未知 → 手动关 */
                ev.data.iot_data = IOT_CMD_FAN_MANUAL_OFF;
              }
            } else {
              printf("[MQTT] fan_control: missing 'mode' param!\n");
            }
          } else if (!strcmp(cmd_name_str, "auto_light")) {
            cJSON *s = cJSON_GetObjectItem(para, "onoff");
            ev.data.iot_data = (s && !strcmp(cJSON_GetStringValue(s), "ON"))
                               ? IOT_CMD_AUTO_LIGHT_ON : IOT_CMD_AUTO_LIGHT_OFF;
          } else if (!strcmp(cmd_name_str, "auto_fan")) {
            cJSON *s = cJSON_GetObjectItem(para, "onoff");
            ev.data.iot_data = (s && !strcmp(cJSON_GetStringValue(s), "ON"))
                               ? IOT_CMD_AUTO_FAN_ON : IOT_CMD_AUTO_FAN_OFF;
          } else if (!strcmp(cmd_name_str, "beep_silence")) {
            ev.data.iot_data = IOT_CMD_BEEP_SILENCE;
          } else if (!strcmp(cmd_name_str, "set_fan_temp")) {
            cJSON *v = cJSON_GetObjectItem(para, "value");
            if (v) { extern void iot_set_fan_temp(float); iot_set_fan_temp((float)v->valuedouble); }
          } else if (!strcmp(cmd_name_str, "set_smoke_alarm")) {
            cJSON *v = cJSON_GetObjectItem(para, "value");
            if (v) { extern void iot_set_smoke_threshold(float); iot_set_smoke_threshold((float)v->valuedouble); }
          } else if (!strcmp(cmd_name_str, "set_sedentary_time")) {
            cJSON *v = cJSON_GetObjectItem(para, "value");
            if (v) { extern void iot_set_sedentary_time(int); iot_set_sedentary_time(v->valueint); }
          } else if (!strcmp(cmd_name_str, "scene_mode")) {
            cJSON *s = cJSON_GetObjectItem(para, "scene");
            if (s) { extern void iot_scene_mode(const char*); iot_scene_mode(cJSON_GetStringValue(s)); }
          }
          if (ev.data.iot_data) smart_desk_event_send(&ev);
        }
      }
    }
  }

  cJSON_Delete(root);
}

/***************************************************************
* 函数名称: wait_message
* 说    明: 等待信息
* 参    数: 无
* 返 回 值: 无
***************************************************************/
int wait_message() {
  static int err_cnt = 0;
  uint8_t rec = MQTTYield(&client, 1000);
  if (rec != 0) {
    err_cnt++;
    if (err_cnt > 5) { mqttConnectFlag = 0; err_cnt = 0; }
  } else {
    err_cnt = 0;
  }
  return mqttConnectFlag;
}

/***************************************************************
* 函数名称: mqtt_init
* 说    明: mqtt初始化
* 参    数: 无
* 返 回 值: 无
***************************************************************/
void mqtt_init() {
  int rc;

  printf("Starting MQTT...\n");

  /*网络初始化*/
  NetworkInit(&network);

begin:
  /* 连接网络*/
  printf("NetworkConnect  ...\n");
  NetworkConnect(&network, HOST_ADDR, 1883);
  printf("MQTTClientInit  ...\n");
  /*MQTT客户端初始化*/
  MQTTClientInit(&client, &network, 2000, sendBuf, sizeof(sendBuf), readBuf,
                 sizeof(readBuf));

  MQTTString clientId = MQTTString_initializer;
  clientId.cstring = CLIENT_ID;

  MQTTString userName = MQTTString_initializer;
  userName.cstring = mqtt_username;

  MQTTString password = MQTTString_initializer;
  password.cstring = mqtt_pwd;

  MQTTPacket_connectData data = MQTTPacket_connectData_initializer;
  data.clientID = clientId;
  data.username = userName;
  data.password = password;
  data.willFlag = 0;
  data.MQTTVersion = 4;
  data.keepAliveInterval = 60;
  data.cleansession = 1;

  printf("MQTTConnect  ...\n");
  rc = MQTTConnect(&client, &data);
  if (rc != 0) {
    printf("MQTTConnect: %d\n", rc);
    NetworkDisconnect(&network);
    MQTTDisconnect(&client);
    osDelay(200);
    goto begin;
  }

  sprintf(subcribe_topic,"$oc/devices/%s/sys/commands/#",mqtt_devid);
  printf("MQTTSubscribe: %s\n", subcribe_topic);
  rc = MQTTSubscribe(&client, subcribe_topic, 0, mqtt_message_arrived);
  if (rc != 0) {
    printf("MQTTSubscribe FAIL: %d\n", rc);
    osDelay(200);
    goto begin;
  }
  printf("MQTTSubscribe OK, waiting for commands...\n");

  mqttConnectFlag = 1;
}

/***************************************************************
* 函数名称: mqtt_is_connected
* 说    明: mqtt连接状态
* 参    数: 无
* 返 回 值: unsigned int 状态
***************************************************************/
unsigned int mqtt_is_connected() { return mqttConnectFlag; }
