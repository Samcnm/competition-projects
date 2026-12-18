#include "k230d_comm.h"
#include "su_03t.h"
#include "smart_desk.h"
#include "smart_desk_event.h"
#include "iot_uart.h"
#include "iot_errno.h"
#include "los_task.h"
#include "ohos_init.h"
#include "cJSON.h"
#include <stdio.h>
#include <string.h>

#define UART_HANDLE  EUART2_M1
#define UART_BAUD    115200
#define RX_BUF_SIZE  512   /* 增大以容纳 caution 级别 JSON */

/* 视觉数据全局变量（smart_desk.c 读取） */
volatile int   k230d_presence = 0;
volatile int   k230d_gesture  = 0;
volatile float k230d_pitch    = 0;
volatile float k230d_yaw      = 0;
volatile float k230d_score    = 0;
volatile float k230d_ear      = 0;
volatile char  k230d_alert_type[32] = {0};
volatile int   k230d_alert_level    = 0;

/* ========== 从 smart_desk.c 获取状态的函数（smart_desk.c 中定义） ========== */
extern int get_motor_state(void);
extern int get_light_state(void);

/* ========== UART 初始化 ========== */
static int k230d_uart_init(void)
{
    IoTUartDeinit(UART_HANDLE);

    IotUartAttribute attr = {0};
    attr.baudRate  = UART_BAUD;
    attr.dataBits  = IOT_UART_DATA_BIT_8;
    attr.parity    = IOT_UART_PARITY_NONE;
    attr.stopBits  = IOT_UART_STOP_BIT_1;
    attr.rxBlock   = IOT_UART_BLOCK_STATE_BLOCK;
    attr.txBlock   = IOT_UART_BLOCK_STATE_BLOCK;

    int ret = IoTUartInit(UART_HANDLE, &attr);
    if (ret != IOT_SUCCESS) {
        printf("[K230D] UART2 init failed, err=%d\n", ret);
    }
    return ret;
}

/* ========== JSON 构建 ========== */
static int build_sensor_json(char *buf, int buf_size,
                             double temp, double humi, double lum,
                             int light_state, int lift_state)
{
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "type", "sensor");
    cJSON_AddNumberToObject(root, "temp", temp);
    cJSON_AddNumberToObject(root, "humi", humi);
    cJSON_AddNumberToObject(root, "lum",  lum);
    cJSON_AddNumberToObject(root, "light", light_state);
    cJSON_AddNumberToObject(root, "lift",  lift_state);

    char *str = cJSON_PrintUnformatted(root);
    int len = snprintf(buf, buf_size, "%s\r\n", str);
    cJSON_free(str);
    cJSON_Delete(root);
    return len;
}

static int build_ack_json(char *buf, int buf_size,
                          const char *cmd, const char *result)
{
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "type", "ack");
    cJSON_AddStringToObject(root, "cmd", cmd);
    cJSON_AddStringToObject(root, "result", result);

    char *str = cJSON_PrintUnformatted(root);
    int len = snprintf(buf, buf_size, "%s\r\n", str);
    cJSON_free(str);
    cJSON_Delete(root);
    return len;
}

/* ========== 视觉 JSON 解析（更新全局变量，发送事件） ========== */
static int k230d_rx_count = 0;  /* 接收计数器 */

static void handle_vision_json(cJSON *root)
{
    k230d_rx_count++;
    if (k230d_rx_count % 10 == 0)
        printf("[K230D] rx: %d msgs\n", k230d_rx_count);

    cJSON *type_obj = cJSON_GetObjectItem(root, "type");
    if (type_obj == NULL || !cJSON_IsString(type_obj)) return;

    const char *t = type_obj->valuestring;

    if (strcmp(t, "presence") == 0) {
        cJSON *v = cJSON_GetObjectItem(root, "val");
        if (v) k230d_presence = v->valueint;
        event_info_t event = {0};
        event.event = event_k230d_vision;
        event.data.vision_code = VISION_PRESENCE;
        smart_desk_event_send(&event);
    }
    else if (strcmp(t, "pose") == 0) {
        cJSON *p = cJSON_GetObjectItem(root, "pitch");
        cJSON *y = cJSON_GetObjectItem(root, "yaw");
        cJSON *s = cJSON_GetObjectItem(root, "score");
        cJSON *e = cJSON_GetObjectItem(root, "ear");
        if (p) k230d_pitch = (float)p->valuedouble;
        if (y) k230d_yaw   = (float)y->valuedouble;
        if (s) k230d_score = (float)s->valuedouble;
        if (e) k230d_ear   = (float)e->valuedouble;
        /* 同步坐姿名 (定义在 smart_desk.c) */
        extern char k230d_posture[16];
        cJSON *pt = cJSON_GetObjectItem(root, "posture");
        if (pt && cJSON_IsString(pt))
            strncpy(k230d_posture, pt->valuestring, 15);
        event_info_t event = {0};
        event.event = event_k230d_vision;
        event.data.vision_code = VISION_POSTURE;
        smart_desk_event_send(&event);
    }
    else if (strcmp(t, "gesture") == 0) {
        cJSON *c = cJSON_GetObjectItem(root, "code");
        if (c) k230d_gesture = c->valueint;
        event_info_t event = {0};
        event.event = event_k230d_vision;
        event.data.vision_code = VISION_GESTURE;
        smart_desk_event_send(&event);
    }
    else if (strcmp(t, "alert") == 0) {
        cJSON *a = cJSON_GetObjectItem(root, "alert");
        cJSON *l = cJSON_GetObjectItem(root, "level");
        if (a && cJSON_IsString(a)) {
            strncpy(k230d_alert_type, a->valuestring, 31);
            k230d_alert_type[31] = '\0';
            k230d_alert_level = (l && cJSON_IsString(l))
                ? (strcmp(l->valuestring,"high")==0 ? 2 : strcmp(l->valuestring,"medium")==0 ? 1 : 0) : 0;
            event_info_t event = {0};
            event.event = event_k230d_vision;
            event.data.vision_code = VISION_ALERT;
            smart_desk_event_send(&event);
            printf("[K230D] Alert: %s (%s)\n", a->valuestring, l ? l->valuestring : "?");
        }
    }
}

/* ========== 命令行命令解析 ========== */
static int parse_k230d_command(const char *json_str)
{
    cJSON *root = cJSON_Parse(json_str);
    if (root == NULL) return -1;

    cJSON *type_obj = cJSON_GetObjectItem(root, "type");
    if (type_obj == NULL || !cJSON_IsString(type_obj) ||
        strcmp(type_obj->valuestring, "cmd") != 0) {
        cJSON_Delete(root);
        return -1;
    }

    cJSON *cmd_obj = cJSON_GetObjectItem(root, "cmd");
    if (cmd_obj == NULL || !cJSON_IsString(cmd_obj)) {
        cJSON_Delete(root);
        return -1;
    }

    int cmd_code = -1;
    const char *cmd_str = cmd_obj->valuestring;

    if      (strcmp(cmd_str, "light_on")    == 0) cmd_code = K230D_CMD_LIGHT_ON;
    else if (strcmp(cmd_str, "light_off")   == 0) cmd_code = K230D_CMD_LIGHT_OFF;
    else if (strcmp(cmd_str, "lift_up")     == 0) cmd_code = K230D_CMD_LIFT_UP;
    else if (strcmp(cmd_str, "lift_down")   == 0) cmd_code = K230D_CMD_LIFT_DOWN;
    else if (strcmp(cmd_str, "lift_stop")   == 0) cmd_code = K230D_CMD_LIFT_STOP;
    else if (strcmp(cmd_str, "get_sensors") == 0) cmd_code = K230D_CMD_GET_SENSORS;

    cJSON_Delete(root);
    return cmd_code;
}

/* ========== 命令名反查（给 ACK 用） ========== */
static const char *cmd_name(int cmd_code)
{
    switch (cmd_code) {
        case K230D_CMD_LIGHT_ON:    return "light_on";
        case K230D_CMD_LIGHT_OFF:   return "light_off";
        case K230D_CMD_LIFT_UP:     return "lift_up";
        case K230D_CMD_LIFT_DOWN:   return "lift_down";
        case K230D_CMD_LIFT_STOP:   return "lift_stop";
        case K230D_CMD_GET_SENSORS: return "get_sensors";
        default:                    return "unknown";
    }
}

/* ========== 行读取（500ms 超时） ========== */
static int uart_read_line(uint8_t *buf, int buf_size)
{
    int total = 0;
    int wait_count = 0;

    while (total < buf_size - 1 && wait_count < 10) {
        uint8_t ch;
        int len = IoTUartRead(UART_HANDLE, &ch, 1);
        if (len <= 0) {
            LOS_Msleep(50);
            wait_count++;
            continue;
        }
        wait_count = 0;
        if (ch == '\n') {
            buf[total] = '\0';
            return total;
        }
        if (ch != '\r') {
            buf[total++] = ch;
        }
    }
    buf[total] = '\0';
    return total;
}

/* ========== 发送传感器数据（被 smart_desk_thread 调用） ========== */
void k230d_send_sensor_data(double temp, double humi, double lum)
{
    char buf[RX_BUF_SIZE];
    int len = build_sensor_json(buf, sizeof(buf),
                                temp, humi, lum,
                                get_light_state(), get_motor_state());
    IoTUartWrite(UART_HANDLE, (uint8_t *)buf, len);
}

/* ========== K230D 通信线程 ========== */
void k230d_comm_thread(void *arg)
{
    (void)arg;

    int ret = k230d_uart_init();
    if (ret != IOT_SUCCESS) return;

    printf("[K230D] UART2 initialized, baud=%d\n", UART_BAUD);

    uint8_t rx_buf[RX_BUF_SIZE];

    while (1) {
        /* 不 memset 整个 buf，只清零前 2 字节，避免丢失 SU-03T 中断数据 */
        rx_buf[0] = 0; rx_buf[1] = 0;

        /* 读一块原始数据（超时 200ms） */
        int total = 0;
        int wait_cnt = 0;
        while (total < 2 && wait_cnt < 20) {
            int n = IoTUartRead(UART_HANDLE, rx_buf + total, 1);
            if (n > 0) { total += n; wait_cnt = 0; }
            else { LOS_Msleep(10); wait_cnt++; }
        }

        if (total >= 2) {
            /* 电机运行时跳过 JSON，优先处理 SU-03T 语音指令 */
            if (get_motor_state() != 0 && rx_buf[0] > 0x03) {
                continue;
            }

            /* 首字节 '{' → K230D JSON */
            if (rx_buf[0] == '{') {
                while (total < 256) {
                    int n = IoTUartRead(UART_HANDLE, rx_buf + total, 1);
                    if (n <= 0) break;
                    uint8_t ch = rx_buf[total];
                    if (ch == '\n') { total++; break; }
                    /* SU-03T 字节(0x00-0x03)中断 JSON → 保留该字节作为新命令首字节 */
                    if (ch <= 0x03) {
                        rx_buf[0] = ch;       /* 移到 buf[0] 作为命令首字节 */
                        total = 1;            /* 设置已读 1 字节, 继续读第二个 */
                        break;
                    }
                    if (ch < 0x20 && ch != '\r' && ch != '\t') { total = 0; break; }
                    total++;
                }
                if (total == 0) continue;  /* 无效数据，重试 */
                if (total == 1 && rx_buf[0] <= 0x03) {
                    /* SU-03T 中断了 JSON → 补读第2字节后直接处理语音指令 */
                    int n = IoTUartRead(UART_HANDLE, rx_buf + 1, 1);
                    if (n > 0) {
                        uint16_t cmd = ((uint16_t)rx_buf[0] << 8) | rx_buf[1];
                        printf("[SU-03T] cmd=0x%04X (interrupted JSON)\n", cmd);
                        smart_desk_su03t_cmd_process((int)cmd);
                    }
                    continue;  /* 跳过 JSON 解析 */
                }
                rx_buf[total] = '\0';

                /* 先解析 JSON */
                static int parse_ok = 0, parse_fail = 0;
                cJSON *json = cJSON_Parse((const char *)rx_buf);
                if (json) {
                    parse_ok++;
                    if (parse_ok <= 3) printf("[K230D] PARSE OK #%d: %s\n", parse_ok, rx_buf);
                } else {
                    parse_fail++;
                    if (parse_fail <= 3) printf("[K230D] PARSE FAIL #%d: [%s]\n", parse_fail, rx_buf);
                }
                if (json) {
                    cJSON *t = cJSON_GetObjectItem(json, "type");
                    if (t && cJSON_IsString(t))
                        k230d_rx_count++;
                    if (k230d_rx_count % 10 == 0)
                        printf("[K230D] JSON ok x%d (type=%s)\n",
                               k230d_rx_count, t ? t->valuestring : "?");
                    if (t && cJSON_IsString(t)) {
                        if (strcmp(t->valuestring, "cmd") == 0) {
                            /* K230D 控制命令 */
                            cJSON *c = cJSON_GetObjectItem(json, "cmd");
                            if (c && cJSON_IsString(c)) {
                                int cmd = parse_k230d_command((const char *)rx_buf);
                                if (cmd >= 0) {
                                    event_info_t ev = {0};
                                    ev.event = event_k230d_cmd;
                                    ev.data.k230d_data = cmd;
                                    smart_desk_event_send(&ev);
                                    char tx[RX_BUF_SIZE];
                                    int l = build_ack_json(tx, sizeof(tx), cmd_name(cmd), "ok");
                                    IoTUartWrite(UART_HANDLE, (uint8_t *)tx, l);
                                    printf("[K230D] cmd: %s\n", cmd_name(cmd));
                                }
                            }
                        } else if (t && cJSON_IsString(t) && strcmp(t->valuestring, "snapshot") == 0) {
                            /* 拍照数据太大(>10KB), 跳过, 仅打印提示 */
                            printf("[K230D] Snapshot received (skipped)\n");
                        } else {
                            /* 视觉数据 (presence/pose/gesture/alert) */
                            handle_vision_json(json);
                        }
                    }
                    cJSON_Delete(json);
                }
            }
            /* 首字节 0x00~0x03 → SU-03T 二进制命令 */
            else if (rx_buf[0] <= 0x03) {
                uint16_t cmd = ((uint16_t)rx_buf[0] << 8) | rx_buf[1];
                printf("[SU-03T] cmd=0x%04X\n", cmd);

                /* 直接执行，不走事件队列（避免被 K230D JSON 淹掉） */
                smart_desk_su03t_cmd_process((int)cmd);
            }
        }

        LOS_Msleep(10);
    }
}

/* ========== 线程创建入口 ========== */
void k230d_comm_init(void)
{
    unsigned int thread_id;
    TSK_INIT_PARAM_S task = {0};
    unsigned int ret = LOS_OK;

    task.pfnTaskEntry = (TSK_ENTRY_FUNC)k230d_comm_thread;
    task.uwStackSize = 4096;
    task.pcName = "k230d comm";
    task.usTaskPrio = 25;

    ret = LOS_TaskCreate(&thread_id, &task);
    if (ret != LOS_OK) {
        printf("Failed to create K230D comm task ret:0x%x\n", ret);
        return;
    }
    printf("K230D communication thread started!\n");
}
