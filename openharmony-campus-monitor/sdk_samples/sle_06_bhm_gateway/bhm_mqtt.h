#ifndef BHM_MQTT_H
#define BHM_MQTT_H

#include <stdint.h>
#include "errcode.h"
#include "bhm_protocol.h"

/*
 * 华为云 IoTDA 北向通道（MQTT over TLS 8883）。
 * 网关 SLE 线程只负责把遥测/告警压进队列，真正的 TLS 收发都在
 * bhm_mqtt 自己的任务里做，避免堵住 SLE 协议栈回调。
 */

/* 启动 MQTT 任务（WiFi 连接 + 建链 + 周期心跳 + 断线重连都在任务内） */
errcode_t bhm_mqtt_start(void);

/* 供业务线程调用：压入待上报遥测。队列满丢最旧，绝不阻塞调用方 */
void bhm_mqtt_publish_telemetry(const bhm_telemetry_t *tel);

/* 供业务线程调用：压入待上报告警 */
void bhm_mqtt_publish_alarm(const bhm_alarm_t *alarm);

/*
 * 节点注册帧到达时调用。只做登记（把 node_id 记下来），
 * 真正向平台声明子设备由 MQTT 任务在连上之后发，
 * 避免在 SLE 回调线程里直接做网络 IO。
 */
void bhm_mqtt_note_node(uint8_t node_id, uint8_t hw_type);

/* 当前是否已连上平台，用于网关状态打印 */
int bhm_mqtt_is_ready(void);

#endif
