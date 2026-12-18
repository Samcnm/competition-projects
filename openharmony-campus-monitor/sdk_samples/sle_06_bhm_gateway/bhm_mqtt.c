/*
 * 网关北向通道：华为云 IoTDA（MQTT over TLS 8883）。
 * 从 wifi_05_mqtt 样例的 IoTDA 实现移植而来，改动：
 *   - 去掉 app_run，改由 bhm_mqtt_start() 从网关入口拉起，与 SLE 共存
 *   - 遥测/告警先进 SPSC 队列，由本模块任务匀速发出，SLE 回调不被 TLS 写阻塞
 *   - 上行改走物模型属性上报（sys/properties/report），节点作为网关的子设备，
 *     各自挂在自己的 sub_devices/{node_id} 主题下
 *   - 节点注册帧到达时只做登记，sub_devices/add 由本任务连上平台后发，
 *     不在 SLE 回调线程里做网络 IO
 */

/*
 * 必须与 paho 库的编译选项保持一致：paho 的 SSLSocket_mbedtls.c 带 -DIOT_LITEOS_ADAPT，
 * 该宏会让 MQTTClient_SSLOptions 多出 los_trustStore/los_keyStore/los_privateKey 等字段
 * （72 字节 -> 100 字节）。这里不定义的话，本文件按 72 字节布局分配 g_ssl_opts，
 * paho 读 los_trustStore(offset 72) 就越界读到相邻静态内存，拿到垃圾指针后在
 * mbedtls_x509_crt_parse 里 Load access fault 崩溃重启。
 */
#define IOT_LITEOS_ADAPT

#include "bhm_mqtt.h"
#include "bhm_node_mgr.h"
#include "bhm_buzzer.h"   /* bhm_buzzer_active()：上报"蜂鸣器当前是否在响" */
#include "wifi/wifi_connect.h"
#include "common_def.h"
#include "soc_osal.h"
#include "app_init.h"
#include "cmsis_os2.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "securec.h"
#include "MQTTClientPersistence.h"
#include "MQTTClient.h"
#include "errcode.h"
#include "cJSON.h"

/* ==================== 华为云 IoTDA 配置 ==================== */
/*
 * ClientId 格式: {device_id}_0_{签名类型}_{时间戳}
 *   签名类型 0: 平台不校验时间戳，密码可以提前算好（当前使用）
 *   签名类型 1: 密码 = HMAC-SHA256(key=UTC时间戳YYYYMMDDHH, msg=device_secret)，
 *              密码每小时变化，需要在设备端实时计算。
 *
 * 下面的密码是按 ClientId 里的时间戳 2026101708 预生成的
 * HMAC-SHA256(key=2026101708, msg=设备密钥)，不是设备密钥本身。
 * 如果以后修改 ClientId 的时间戳，需要重新生成密码。
 */
#define IOTDA_HOST        "b07bdf862e.st1.iotda-device.cn-north-4.myhuaweicloud.com"
#define IOTDA_URI         "ssl://" IOTDA_HOST ":8883"
#define IOTDA_PRODUCT_ID  "6ad330b3cbb0cf6bb98e0620"
#define IOTDA_DEVICE_ID   IOTDA_PRODUCT_ID "_monitoring_system"
#define IOTDA_USERNAME    IOTDA_DEVICE_ID
#define IOTDA_PASSWORD    "a8da1435a4a42e541c96be55beeb1639484d3f9a8be4c23119bfc66db5ffb38b"
#define IOTDA_CLIENT_ID   IOTDA_DEVICE_ID "_0_0_2026101708"

#define TOPIC_MSG_UP      "$oc/devices/" IOTDA_DEVICE_ID "/sys/messages/up"
#define TOPIC_CMD_SUB     "$oc/devices/" IOTDA_DEVICE_ID "/sys/commands/#"
#define TOPIC_CMD_RSP_FMT "$oc/devices/" IOTDA_DEVICE_ID "/sys/commands/response/request_id=%s"

/*
 * 属性上报：**整套系统在平台上就是这一台设备**，所有节点数据都发到这里。
 *
 * 2026-11-12 按需求改成单设备接入：不拆子设备、不声明子设备、不使用
 * 网关专属主题。实测该设备在控制台是「直连设备」，订阅 sub_devices/add_response
 * 直接被拒（rc=128），子设备那套本来就不可用；单设备方案反而更简单、更稳。
 * 节点之间靠"不同节点只报自己的属性名"来区分（vib_switch1/vib_switch2 等）。
 */
#define TOPIC_PROP_UP     "$oc/devices/" IOTDA_DEVICE_ID "/sys/properties/report"

/* 2026-11-12 单设备接入：子设备相关的 device_id 模板、声明主题、add_response
 * 处理全部删除。平台侧只认这一台设备，所有属性都发到它的 sys/properties/report。 */

/*
 * 联调期兜底：属性上报走物模型，一旦某个 property 没在控制台定义，
 * 平台会静默丢整条报文且 MQTT 侧没有任何 ACK，现场完全看不出所以然。
 * 所以在 messages/up 上再发一份原始 JSON，至少"平台收到了什么"是可见的。
 * 物模型核对通过后把这里改成 0 即可。
 *
 * 2026-11-06 置 0，原因是它把上行流量翻倍并直接打爆队列：
 * 三个节点每 2s 各上报一次，开 RAW_DUMP 时每次要发 subprop + messages/up
 * 两条（每 2s 6 条），加上网关自身属性 1 条/5s，队列(16 深)持续排不满，
 * 日志里反复出现 "[iotda] queue full, dropped oldest"——那就是上云在丢数据，
 * 平台上看到的数据是有洞的。messages/up 这一份对控制台没有任何额外价值
 * （物模型属性已经在 subprop 里），关掉后流量减半，队列立刻排空。
 * 排查"平台到底收没收到"时再临时置 1，看完改回 0。
 */
#define BHM_IOTDA_RAW_DUMP 0

/* 属性上报的 service_id，必须与 IoTDA 控制台里建的物模型一致 */
#define IOTDA_SVC_BASE    "base"
#define IOTDA_SVC_ALARM   "alarm"
#define IOTDA_SVC_GATEWAY "gateway"

#define KEEP_ALIVE_INTERVAL 120 /* 心跳间隔（秒），华为云建议 120s */
#define REPORT_INTERVAL_S   5   /* 链路上行周期（秒） */
#define RECONNECT_DELAY     500 /* osDelay 单位 10ms，500 = 5s */

#define BHM_MQTT_TASK_STACK_SIZE 0x3000
/* 比 SLE 网关任务(24)略低，建链和重连的忙等不让星闪收发饿着 */
#define BHM_MQTT_TASK_PRIO       26

/* ---------------- 待上报队列（单生产单消费） ---------------- */

/*
 * 队列深度。16 是关 RAW_DUMP 之前定的，那时每 2s 要发 6 条，
 * TLS 往返慢一点就积压，日志里全是 "queue full, dropped oldest"。
 * 现在流量减半仍然留 32：节点重连后会集中补一段历史帧，
 * 深一点的队列能让这段突发整个吞下去，不丢给平台。
 */
#define BHM_MQTT_QUEUE_DEPTH 32

typedef struct {
    uint8_t type; /* bhm_msg_type_t：TELEMETRY 或 ALARM */
    union {
        bhm_telemetry_t tel;
        bhm_alarm_t alarm;
    } u;
} bhm_mqtt_item_t;

static volatile bhm_mqtt_item_t g_queue[BHM_MQTT_QUEUE_DEPTH];
static volatile uint32_t g_q_head; /* 任务侧读 */
static volatile uint32_t g_q_tail; /* 业务侧写 */
static volatile uint32_t g_q_drop;

/* ---------------- MQTT 客户端状态 ---------------- */

static MQTTClient client = NULL;
static volatile MQTTClient_deliveryToken deliveredToken;
extern int MQTTClient_init(void); /* 声明外部初始化函数 */

/* TLS 配置，保持静态生命周期，避免 connect 之后指针失效 */
static MQTTClient_SSLOptions g_ssl_opts = MQTTClient_SSLOptions_initializer;

static volatile int g_conn_lost = 0;
static volatile int g_cmd_pending = 0;
static char g_cmd_request_id[64] = {0};
static char g_cmd_name[64] = {0};
static char g_cmd_service_id[64] = {0};

/* ---------------- 节点硬件形态登记 ---------------- */
/*
 * 单设备接入：平台侧不再有子设备，这里只保留"每个 node_id 是什么硬件形态"，
 * 用来决定该节点的上报报文里带哪些属性（tilt/vib、crack、环境三种）。
 * 写方是 SLE 回调线程（节点注册时），读方是 MQTT 任务；单字节赋值，
 * 与上面的上报队列同一套并发假设。
 */
static volatile uint8_t g_sub_hw[BHM_MAX_NODES + 1];

void bhm_mqtt_note_node(uint8_t node_id, uint8_t hw_type)
{
    if (node_id < 1 || node_id > BHM_MAX_NODES) {
        return;
    }
    g_sub_hw[node_id] = hw_type;
}

static void delivered(void *context, MQTTClient_deliveryToken dt)
{
    unused(context);
    deliveredToken = dt;
}

/*
 * 从命令 Topic 中取出 request_id
 * topic 形如: $oc/devices/{id}/sys/commands/request_id=xxxx
 */
static void extract_request_id(const char *topic)
{
    const char *p = strstr(topic, "request_id=");
    size_t len = 0;

    g_cmd_request_id[0] = '\0';
    if (p == NULL) {
        return;
    }
    p += strlen("request_id=");
    len = strlen(p);
    if (len >= sizeof(g_cmd_request_id)) {
        len = sizeof(g_cmd_request_id) - 1;
    }
    memcpy(g_cmd_request_id, p, len);
    g_cmd_request_id[len] = '\0';
}

/*
 * 解析华为云命令 JSON，命令格式类似:
 * {"service_id":"...","command_name":"...","paras":{...}}
 * 这里只做解析和日志，具体硬件动作等确认产品模型后再加。
 */
static void parse_command(const char *payload, int payload_len)
{
    char buf[512];
    int len = payload_len;
    cJSON *root = NULL;
    cJSON *item = NULL;
    cJSON *paras = NULL;

    if (len > (int)sizeof(buf) - 1) {
        len = (int)sizeof(buf) - 1;
    }
    memcpy(buf, payload, len);
    buf[len] = '\0';

    root = cJSON_Parse(buf);
    if (root == NULL) {
        printf("[iotda] command json parse failed: %s\n", buf);
        return;
    }

    g_cmd_service_id[0] = '\0';
    g_cmd_name[0] = '\0';

    item = cJSON_GetObjectItem(root, "service_id");
    if (cJSON_IsString(item)) {
        strncpy(g_cmd_service_id, item->valuestring, sizeof(g_cmd_service_id) - 1);
        g_cmd_service_id[sizeof(g_cmd_service_id) - 1] = '\0';
    }

    item = cJSON_GetObjectItem(root, "command_name");
    if (cJSON_IsString(item)) {
        strncpy(g_cmd_name, item->valuestring, sizeof(g_cmd_name) - 1);
        g_cmd_name[sizeof(g_cmd_name) - 1] = '\0';
    }

    paras = cJSON_GetObjectItem(root, "paras");
    if (paras != NULL) {
        char *paras_str = cJSON_PrintUnformatted(paras);
        printf("[iotda] service=%s cmd=%s paras=%s\n",
               g_cmd_service_id, g_cmd_name, paras_str != NULL ? paras_str : "null");
        cJSON_free(paras_str);
    } else {
        printf("[iotda] service=%s cmd=%s\n", g_cmd_service_id, g_cmd_name);
    }

    cJSON_Delete(root);
}

static int messageArrived(void *context, char *topicname, int topiclen, MQTTClient_message *message)
{
    unused(context);
    unused(topiclen);

    printf("[iotda] command topic=%s payload=%.*s\n",
           topicname, message->payloadlen, (char *)message->payload);

    extract_request_id(topicname);
    parse_command((const char *)message->payload, message->payloadlen);
    g_cmd_pending = 1;

    MQTTClient_freeMessage((MQTTClient_message **)&message);
    MQTTClient_free(topicname);
    return 1;
}

static void connlost(void *context, char *cause)
{
    unused(context);
    printf("[iotda] connection lost: %s\n", cause != NULL ? cause : "unknown");
    g_conn_lost = 1;
}

/*
 * 满窗口时 paho 在 LiteOS 适配分支直接返回失败而不入队，此时报文尚未分配 msgid，
 * 重试不会造成重复投递，所以这里做有界重试兜底。
 * osDelay 让出 CPU，后台 MQTTClient_run 线程才有机会收 PUBACK、腾出在飞窗口。
 */
#define MQTT_PUBLISH_RETRY 5
#define MQTT_PUBLISH_RETRY_DELAY_MS 50

/*
 * 上行 topic 是固定的 $oc/devices/<43位设备ID>/...，每条日志都原文重复一遍
 * 要占掉 71 字符，而实际只有这几个 topic 在用。命令响应的 topic 才带 request_id，
 * 需要原文，所以只对固定 topic 打缩写。
 */
static const char *short_topic(const char *topic)
{
    if (strcmp(topic, TOPIC_MSG_UP) == 0) {
        return "up";
    }
    if (strcmp(topic, TOPIC_PROP_UP) == 0) {
        return "prop";
    }
    return topic;
}

static int mqtt_publish(const char *topic, const char *payload)
{
    MQTTClient_message pubmsg = MQTTClient_message_initializer;
    MQTTClient_deliveryToken token;
    int ret;
    int try;

    pubmsg.payload = (void *)payload;
    pubmsg.payloadlen = (int)strlen(payload);
    pubmsg.qos = 1;
    pubmsg.retained = 0;

    for (try = 0; try < MQTT_PUBLISH_RETRY; try++) {
        ret = MQTTClient_publishMessage(client, topic, &pubmsg, &token);
        if (ret == MQTTCLIENT_SUCCESS) {
            /*
             * 遥测是每 2s 一条的高频报文，payload 有 200 多字符，
             * 整条打出来三个节点一轮就把串口刷满了（关 RAW_DUMP 之前
             * 一帧遥测要在串口上占三行，其中两行是这个）。
             * 所以遥测只打主题加长度，够判断"发没发出去"；
             * 告警/子设备声明这种低频又关键的原样打，排查时要用。
             */
            const char *name = short_topic(topic);
            /*
             * 单设备接入后所有属性都走 "prop" 主题，其中遥测每 2 秒一条、
             * 三个节点一轮就是 1.5 条/秒——整条 JSON 打出来会把串口刷满，
             * 和 2026-11-06 那次"遥测刷屏"是同一个坑。所以属性上报只打长度，
             * 够判断"发没发出去"；真正要看内容时开 BHM_IOTDA_RAW_DUMP。
             */
            if (strcmp(name, "prop") == 0) {
                printf("[iotda] pub %s %dB\n", name, pubmsg.payloadlen);
            } else {
                printf("[iotda] pub %s %s\n", name, payload);
            }
            return 0;
        }
        printf("[iotda] pub retry %d rc=%d %s\n", try, ret, short_topic(topic));
        osDelay(MQTT_PUBLISH_RETRY_DELAY_MS);
    }

    printf("[iotda] pub failed rc=%d %s\n", ret, short_topic(topic));
    return ret;
}

/* 定点数（0.01 单位）格式化成 JSON 数字，避免引入 %f */
static void fmt_centi(char *out, size_t out_size, int32_t centi)
{
    uint32_t abs_val = (centi < 0) ? (uint32_t)(-centi) : (uint32_t)centi;

    if (centi < 0) {
        snprintf(out, out_size, "-%u.%02u", abs_val / 100, abs_val % 100);
    } else {
        snprintf(out, out_size, "%u.%02u", abs_val / 100, abs_val % 100);
    }
}

/*
 * 遥测属性上报。properties 里的名字必须与 IoTDA 控制台物模型里定义的
 * 属性名逐个对上，少一个平台就丢整条报文（MQTT 侧没有任何 ACK，
 * 现场只看串口日志根本发现不了）。新增属性前先在控制台建好。
 *
 * 单设备接入（2026-11-12 按需求定）：整套系统在平台上就是这一台设备，
 * 不拆子设备、不使用 node_id。三个节点的数据都发到同一台设备的同一个
 * `base` service 里，靠**属性名**区分来源。
 *
 * 按节点裁剪上报内容：以前每帧带全部属性、没有的填 0，三份数据写同一个影子
 * 后写覆盖，node3 刚报的 27.2℃ 会在 2 秒后被 node1 的 temperature=0 冲掉。
 * 现在只报本节点真有的字段，平台对没上报的属性保持原值，互不覆盖。
 *
 * 各节点上报的属性（对应需求里"每个节点只上传自己测的量"）：
 *   node1 倾角/加速度/振动：tilt_pitch tilt_roll vibration vib_switch1
 *   node2 裂缝/振动：        crack_mm crack2_valid vib_switch2
 *   node3 环境：             temperature humidity light smoke
 *   所有节点每帧都带 buzzer（蜂鸣器当前状态 0/1）。
 *
 * 字段单位：tilt 0.01°、vibration mg、crack_mm 直接是 mm（两位小数）。
 * vib_switch1/2 的含义是"近 30 秒内捕获过有效振动冲击"，不是"正在振动"。
 */
static void publish_telemetry(const bhm_telemetry_t *tel)
{
    char temp_str[16];
    char humi_str[16];
    char crack_str[16];
    char payload[384];

    if (tel->node_id == 0 || tel->node_id > BHM_MAX_NODES) {
        printf("[iotda] telemetry dropped, bad node_id:%u\n", tel->node_id);
        return;
    }

    fmt_centi(temp_str, sizeof(temp_str), tel->temperature);
    fmt_centi(humi_str, sizeof(humi_str), tel->humidity);
    /* crack_width2 帧里是 0.01mm，这里换算成 mm 两位小数，属性名用 crack_mm */
    fmt_centi(crack_str, sizeof(crack_str), (int32_t)tel->crack_width2);

    uint8_t hw = g_sub_hw[tel->node_id];
    /* 蜂鸣器状态：整套系统只有一个声光预警，"当前在响"就是设备的蜂鸣器状态 */
    uint8_t buzzer = (uint8_t)(bhm_buzzer_active() != 0 ? 1u : 0u);

    if (hw == BHM_HW_TILT_VIB) {
        /*
         * 节点1：倾斜角 + 加速度 + 振动开关。
         * vib_switch1 的含义是"近 30 秒内捕获过有效振动冲击"（见 bhm_node.c 的
         * 中断 + 30s 保持逻辑），不是"此刻正在振动"。
         */
        snprintf(payload, sizeof(payload),
                 "{\"services\":[{\"service_id\":\"%s\",\"properties\":{"
                 "\"tilt_pitch\":%d,\"tilt_roll\":%d,\"vibration\":%u,"
                 "\"vib_switch1\":%u,\"buzzer\":%u}}]}",
                 IOTDA_SVC_BASE, tel->tilt_pitch, tel->tilt_roll, tel->vibration,
                 (tel->flags & BHM_FLAG_VIB) ? 1 : 0, buzzer);
    } else if (hw == BHM_HW_CRACK) {
        /*
         * 节点2：只有一颗 VL53L1X，所以只有一个测距值 crack_mm（mm，两位小数）。
         * crack2_valid：1=这次是有效测距，0=传感器异常/断线/读数无效。
         * 振动开关用 vib_switch2，和节点1 的 vib_switch1 分开。
         */
        snprintf(payload, sizeof(payload),
                 "{\"services\":[{\"service_id\":\"%s\",\"properties\":{"
                 "\"crack_mm\":%s,\"crack2_valid\":%u,"
                 "\"vib_switch2\":%u,\"buzzer\":%u}}]}",
                 IOTDA_SVC_BASE, crack_str,
                 (tel->flags & BHM_FLAG_CRACK2_VALID) ? 1 : 0,
                 (tel->flags & BHM_FLAG_VIB) ? 1 : 0, buzzer);
    } else if (hw == BHM_HW_ENVIRON) {
        /* 节点3：温度 + 湿度 + 烟雾 + 光照 */
        snprintf(payload, sizeof(payload),
                 "{\"services\":[{\"service_id\":\"%s\",\"properties\":{"
                 "\"temperature\":%s,\"humidity\":%s,"
                 "\"light\":%u,\"smoke\":%u,\"buzzer\":%u}}]}",
                 IOTDA_SVC_BASE, temp_str, humi_str, tel->light,
                 (tel->flags & BHM_FLAG_SMOKE) ? 1 : 0, buzzer);
    } else {
        /* 未知形态 / 合成节点：全量上报，不漏数据 */
        snprintf(payload, sizeof(payload),
                 "{\"services\":[{\"service_id\":\"%s\",\"properties\":{"
                 "\"temperature\":%s,\"humidity\":%s,\"light\":%u,\"smoke\":%u,"
                 "\"pir\":%u,\"vib_switch1\":%u,\"vib_switch2\":%u,"
                 "\"vibration\":%u,\"crack_mm\":%s,"
                 "\"crack_valid\":%u,\"crack2_valid\":%u,"
                 "\"tilt_pitch\":%d,\"tilt_roll\":%d,"
                 "\"buzzer\":%u,\"seq\":%u}}]}",
                 IOTDA_SVC_BASE, temp_str, humi_str, tel->light,
                 (tel->flags & BHM_FLAG_SMOKE) ? 1 : 0,
                 (tel->flags & BHM_FLAG_PIR) ? 1 : 0,
                 (tel->flags & BHM_FLAG_VIB) ? 1 : 0,
                 (tel->flags & BHM_FLAG_VIB) ? 1 : 0,
                 tel->vibration, crack_str,
                 (tel->flags & BHM_FLAG_CRACK_VALID) ? 1 : 0,
                 (tel->flags & BHM_FLAG_CRACK2_VALID) ? 1 : 0,
                 tel->tilt_pitch, tel->tilt_roll, buzzer, tel->seq);
    }
    /* 单设备接入：所有节点数据都发到这台设备自己的属性主题 */
    (void)mqtt_publish(TOPIC_PROP_UP, payload);

#if BHM_IOTDA_RAW_DUMP
    snprintf(payload, sizeof(payload),
             "{\"msg_type\":\"telemetry\",\"device\":\"%s\",\"node_id\":%u,\"seq\":%u,"
             "\"pitch\":%d,\"roll\":%d,\"vibration\":%u,\"crack_width\":%u,\"crack_width2\":%u,"
             "\"temperature\":%s,\"humidity\":%s,\"light\":%u,\"flags\":%u,\"smoke\":%u}",
             IOTDA_DEVICE_ID, tel->node_id, tel->seq, tel->tilt_pitch, tel->tilt_roll,
             tel->vibration, tel->crack_width, tel->crack_width2, temp_str, humi_str,
             tel->light, tel->flags, (tel->flags & BHM_FLAG_SMOKE) ? 1 : 0);
    (void)mqtt_publish(TOPIC_MSG_UP, payload);
#endif
}

/*
 * 告警上报（alarm service）。
 *
 * 单设备接入后不再有子设备，alarm 也挂在同一个设备上。调用方保证只在
 * "蜂鸣器刚从静止开始响"那一刻调一次（见 bhm_gateway.c 的 TELEMETRY 分支），
 * 持续响期间不重复推，满足"告警事件只上报一次、别刷屏"的要求。
 * node_id 不进载荷：需求明确不使用 node_id。
 */
static void publish_alarm(const bhm_alarm_t *alarm)
{
    char payload[320];

    snprintf(payload, sizeof(payload),
             "{\"services\":[{\"service_id\":\"%s\",\"properties\":{"
             "\"alarm_type\":%u,\"level\":%u,\"value\":%d}}]}",
             IOTDA_SVC_ALARM, alarm->alarm_type, alarm->level, alarm->value);
    (void)mqtt_publish(TOPIC_PROP_UP, payload);

#if BHM_IOTDA_RAW_DUMP
    snprintf(payload, sizeof(payload),
             "{\"msg_type\":\"alarm\",\"device\":\"%s\",\"node_id\":%u,"
             "\"alarm_type\":%u,\"level\":%u,\"value\":%d}",
             IOTDA_DEVICE_ID, alarm->node_id, alarm->alarm_type, alarm->level, alarm->value);
    (void)mqtt_publish(TOPIC_MSG_UP, payload);
#endif
}

/*
 * 三个节点当前的在线位图：bit0=节点1，bit1=节点2，bit2=节点3。
 * 只有"已注册且链路内有遥测"的 ONLINE 态算在线；连上但还没注册的 LINKED、
 * 以及曾经在线现在掉线的 OFFLINE 都不置位。
 * 平台上看数值即可：5 = 节点1+3 在线、节点2 掉了。
 */
static uint8_t bhm_node_online_mask(void)
{
    uint8_t mask = 0;

    for (uint8_t id = 1; id <= 3 && id <= BHM_MAX_NODES; id++) {
        uint8_t st = BHM_NODE_IDLE;
        (void)bhm_node_info_of(id, &st, NULL);
        if (st == BHM_NODE_ONLINE) {
            mask |= (uint8_t)(1u << (id - 1));
        }
    }
    return mask;
}

/*
 * 周期性状态上报（每 5 秒）：uptime + 节点在线位图。
 *
 * 位图单独发一条小报文（service_id 仍用 base）：这样控制台万一还没建
 * node_online_mask 这个属性，平台只会丢掉这一条，uptime 和遥测不受影响。
 */
static void publish_gateway_props(unsigned int uptime_s)
{
    char payload[192];
    uint8_t mask = bhm_node_online_mask();

    snprintf(payload, sizeof(payload),
             "{\"services\":[{\"service_id\":\"%s\",\"properties\":{"
             "\"uptime\":%u}}]}",
             IOTDA_SVC_GATEWAY, uptime_s);
    (void)mqtt_publish(TOPIC_PROP_UP, payload);

    snprintf(payload, sizeof(payload),
             "{\"services\":[{\"service_id\":\"%s\",\"properties\":{"
             "\"node_online_mask\":%u}}]}",
             IOTDA_SVC_BASE, (unsigned)mask);
    (void)mqtt_publish(TOPIC_PROP_UP, payload);
}

/*
 * 回应平台命令
 */
static void publish_command_response(void)
{
    char topic[192];
    char payload[256];

    if (g_cmd_request_id[0] == '\0') {
        printf("[iotda] no request_id, skip response\n");
        return;
    }

    snprintf(topic, sizeof(topic), TOPIC_CMD_RSP_FMT, g_cmd_request_id);
    snprintf(payload, sizeof(payload),
             "{\"result_code\":0,\"response_name\":\"COMMAND_RESPONSE\","
             "\"paras\":{\"result\":\"success\"}}");
    (void)mqtt_publish(topic, payload);
}

/*
 * 把队列里积压的遥测/告警发完。一次最多发一半队列，
 * 避免连不上平台时 task 一直闷头补历史数据。
 */
static void queue_drain(void)
{
    uint32_t budget = BHM_MQTT_QUEUE_DEPTH / 2;

    while (budget-- > 0) {
        uint32_t head = g_q_head;
        uint32_t tail = g_q_tail;
        if (head == tail) {
            return;
        }
        const bhm_mqtt_item_t *item = (const bhm_mqtt_item_t *)&g_queue[head % BHM_MQTT_QUEUE_DEPTH];
        if (item->type == BHM_MSG_ALARM) {
            publish_alarm(&item->u.alarm);
        } else {
            publish_telemetry(&item->u.tel);
        }
        g_q_head = head + 1;
    }
}

/*
 * 建立一次 MQTT TLS 连接并订阅命令 Topic
 */
static errcode_t mqtt_connect_once(void)
{
    int ret;
    MQTTClient_connectOptions conn_opts = MQTTClient_connectOptions_initializer;

    ret = MQTTClient_create(&client, IOTDA_URI, IOTDA_CLIENT_ID,
                            MQTTCLIENT_PERSISTENCE_NONE, NULL);
    if (ret != MQTTCLIENT_SUCCESS) {
        printf("[iotda] create failed rc=%d\n", ret);
        return ERRCODE_FAIL;
    }

    conn_opts.keepAliveInterval = KEEP_ALIVE_INTERVAL;
    conn_opts.cleansession = 1;
    conn_opts.MQTTVersion = MQTTVERSION_3_1_1;
    conn_opts.connectTimeout = 10;
    conn_opts.username = IOTDA_USERNAME;
    conn_opts.password = IOTDA_PASSWORD;

    /*
     * 先用加密连接、但不校验证书，保证第一次能跑通；
     * 后续把华为云 CA 证书通过 los_trustStore 嵌进来后，
     * 把 enableServerCertAuth 改成 1。
     */
    g_ssl_opts.enableServerCertAuth = 0;
    g_ssl_opts.verify = 0;
    g_ssl_opts.sslVersion = MQTT_SSL_VERSION_TLS_1_2;
    conn_opts.ssl = &g_ssl_opts;

    MQTTClient_setCallbacks(client, NULL, connlost, messageArrived, delivered);

    ret = MQTTClient_connect(client, &conn_opts);
    if (ret != MQTTCLIENT_SUCCESS) {
        printf("[iotda] connect failed rc=%d\n", ret);
        MQTTClient_destroy(&client);
        client = NULL;
        return ERRCODE_FAIL;
    }

    ret = MQTTClient_subscribe(client, TOPIC_CMD_SUB, 1);
    if (ret != MQTTCLIENT_SUCCESS) {
        printf("[iotda] subscribe failed rc=%d\n", ret);
        MQTTClient_disconnect(client, 1000);
        MQTTClient_destroy(&client);
        client = NULL;
        return ERRCODE_FAIL;
    }

    /*
     * 单设备接入：不再订阅 sys/gateway/... 这类网关专属主题。
     * 之前订阅 sub_devices/add_response 被平台拒（rc=128），每次连上都刷三条
     * WARN，纯噪音。现在只订命令主题（上面那条）。
     */
    printf("[iotda] connected (TLS 8883), client_id=%s\n", IOTDA_CLIENT_ID);
    return ERRCODE_SUCC;
}

/*
 * MQTT 任务：WiFi -> TLS 连接 -> 发队列/心跳/命令响应 -> 断线重连
 */
static void *bhm_mqtt_task(const char *arg)
{
    unsigned int tick = 0;

    unused(arg);

    /*
     * 只能调一次：本平台的 MQTTClient_init() 没有 "已初始化就跳过" 的判断，
     * 每次调用都新建 8 个 mutex 并覆盖静态指针，旧的直接泄漏。
     * 放在重连循环外面，否则连不上平台时很快就把 mutex 资源耗尽。
     */
    MQTTClient_init();

    /*
     * paho 在 IOT_LITEOS_ADAPT 下不会调 Log_initialize()，trace_level 一直是默认的
     * TRACE_MINIMUM，于是每条 PUBACK 都要打三行（PUBACK msgid / PUBACK received /
     * Calling deliveryComplete）。三个节点一轮就是 12 行纯噪音，把本项目的日志全淹了。
     * MQTTCLIENT_TRACE_ERROR 是允许的最细级别，真实的连接错误仍会输出。
     */
    MQTTClient_setTraceLevel(MQTTCLIENT_TRACE_ERROR);

    while (wifi_connect() != ERRCODE_SUCC) {
        printf("[iotda] wifi connect failed, retry...\n");
        osDelay(RECONNECT_DELAY);
    }
    osDelay(200); /* 200: 延时2s，等待网络连接稳定 */

    while (1) {
        if (mqtt_connect_once() != ERRCODE_SUCC) {
            osDelay(RECONNECT_DELAY);
            continue;
        }

        g_conn_lost = 0;
        g_cmd_pending = 0;
        tick = 0;

        while (!g_conn_lost && MQTTClient_isConnected(client)) {
            /*
             * paho 同步客户端没有自己的收发线程，PINGREQ 心跳和下行报文
             * （命令、add_response）都靠 yield 驱动。官方 wifi_05_mqtt 例程
             * 每 100ms publish 一次，间接把 yield 带了进去；我们发布频率低、
             * 且发布失败时根本不会走到 yield， broker 超过 1.5*keepalive(120s)
             * 没收到心跳就把设备判离线。所以这里显式补一次。
             */
            MQTTClient_yield();

            osDelay(100); /* 100: 延时100ms */
            tick++;

            queue_drain();

            if (g_cmd_pending) {
                publish_command_response();
                g_cmd_pending = 0;
            }

            if ((tick % REPORT_INTERVAL_S) == 0) {
                /* tick 单位是 100ms，这里换算成秒，别把 tick 直接当 uptime 发出去 */
                publish_gateway_props(tick / 10);
            }
        }

        printf("[iotda] link down, reconnecting...\n");
        if (client != NULL && MQTTClient_isConnected(client)) {
            MQTTClient_disconnect(client, 1000);
        }
        if (client != NULL) {
            MQTTClient_destroy(&client);
            client = NULL;
        }
        g_conn_lost = 0;
        osDelay(RECONNECT_DELAY);
    }
    return NULL;
}

/* ---------------- 对外接口 ---------------- */

static void queue_push(uint8_t type, const void *data, uint32_t size)
{
    uint32_t tail = g_q_tail;
    uint32_t head = g_q_head;

    if (tail - head >= BHM_MQTT_QUEUE_DEPTH) {
        /* 满了丢最旧，保证最新数据先到平台 */
        g_q_head = head + 1;
        g_q_drop++;
        if ((g_q_drop % (BHM_MQTT_QUEUE_DEPTH / 2)) == 1) {
            printf("[iotda] queue full, dropped oldest (total:%u)\n", g_q_drop);
        }
    }

    bhm_mqtt_item_t *item = (bhm_mqtt_item_t *)&g_queue[tail % BHM_MQTT_QUEUE_DEPTH];
    item->type = type;
    (void)memcpy_s(&item->u, sizeof(item->u), data, size);
    g_q_tail = tail + 1;
}

void bhm_mqtt_publish_telemetry(const bhm_telemetry_t *tel)
{
    if (tel == NULL) {
        return;
    }
    queue_push(BHM_MSG_TELEMETRY, tel, sizeof(*tel));
}

void bhm_mqtt_publish_alarm(const bhm_alarm_t *alarm)
{
    if (alarm == NULL) {
        return;
    }
    queue_push(BHM_MSG_ALARM, alarm, sizeof(*alarm));
}

int bhm_mqtt_is_ready(void)
{
    return (client != NULL && MQTTClient_isConnected(client)) ? 1 : 0;
}

errcode_t bhm_mqtt_start(void)
{
    osal_task *task_handle = NULL;

    osal_kthread_lock();
    task_handle = osal_kthread_create((osal_kthread_handler)bhm_mqtt_task, 0, "bhm_mqtt_task",
                                      BHM_MQTT_TASK_STACK_SIZE);
    if (task_handle != NULL) {
        (void)osal_kthread_set_priority(task_handle, BHM_MQTT_TASK_PRIO);
        osal_kfree(task_handle);
    }
    osal_kthread_unlock();

    if (task_handle == NULL) {
        printf("[iotda] create bhm_mqtt_task failed\n");
        return ERRCODE_FAIL;
    }
    printf("[iotda] bhm_mqtt_task up\n");
    return ERRCODE_SUCC;
}
