#include "bhm_gateway.h"
#include "bhm_node_mgr.h"
#include "bhm_mqtt.h"
#include "bhm_alarm.h"
#include "bhm_gw_ui.h"
#include "common_def.h"
#include "app_init.h"
#include "soc_osal.h"
#include "sle_device_discovery.h"
#include "securec.h"
#include "sle_errcode.h"
#include "sle_connection_manager.h"
#include "sle_ssap_server.h"
#include "callbacks.h"

#define BHM_TASK_PRIO 24
#define BHM_TASK_STACK_SIZE 0x2000

/*
 * 主循环节拍。取 200ms 而不是 1s：蜂鸣器的 L3 档是"响 500ms 停 250ms"，
 * 1s 的粒度会把连续声切成断续声，听不出"严重"和"警告"的区别。
 * 节点离线判定与状态打印只是跟着变快，不受影响——它们看的是 jiffies 差值。
 */
#define BHM_LOOP_PERIOD_MS 200
/*
 * 节点表打印周期。一次 4 行（汇总 + 每个槽位一行），10s 一轮在演示时
 * 会把遥测行冲散；30s 足够看链路变化，又不至于刷屏。
 */
#define BHM_DUMP_PERIOD_MS 30000

/*
 * 网关侧阈值判定用的"采样间隔"。网关没有本地采样，只有节点上报上来的帧，
 * 所以按节点默认遥测周期取。它必须和节点侧 BHM_TELEMETRY_PERIOD_MS 一致：
 * 告警 FSM 按毫秒累计，两边间隔取成一样，升档时刻才落在同一根时间轴上。
 * 节点若被命令改过周期，这里不会跟着变，只会让升档快慢略有偏差，最终档位不变。
 */
#define BHM_GW_TEL_PERIOD_MS 2000

/*
 * 阈值告警台账。按 node_id 索引（1..BHM_MAX_NODES）而不是按槽位：
 * 槽位在节点重连时会被整块 memset 清掉（bhm_node_link），锁存的档位和
 * 滞环计时不能跟着没。节点掉线再回来，FSM 接着上次的档位继续跑，
 * 不会因为一次重连从 L3 莫名其妙掉回正常。
 * 0 号槽闲置，node_id 从 1 开始。
 */
#define BHM_ALARM_SLOTS (BHM_MAX_NODES + 1)
static bhm_alarm_state_t g_alarm_st[BHM_ALARM_SLOTS];
/*
 * 每个节点上一帧的振动标志，用来在网关侧取 0→1 的边沿。
 * 节点上传的 vib_switch 是"近 30 秒内有冲击"的保持值，直接喂 FSM 会让
 * 网关蜂鸣器跟着响 30 秒；只喂边沿那一帧，告警几秒内就退。
 */
static uint8_t g_vib_prev[BHM_ALARM_SLOTS];

/*
 * 遥测日志节流。三个节点每 2s 各来一帧，值不变的时候整行刷屏会把
 * 注册/掉线/告警这些真正有用的行冲掉。按 node_id 各记一份上次打过什么，
 * "变了才打 + 定期心跳"，和节点侧 bhm_send_telemetry 一个套路。
 * seq/node_id 排除在比较外——seq 每帧都变，比了等于每帧都打。
 * 写在 SLE 回调线程里，每个 node_id 只有一条链路进来，不需要加锁。
 */
#define BHM_GW_TEL_LOG_PERIOD 30 /* 30 帧 x 2s = 60s 一条心跳 */
typedef struct {
    bhm_telemetry_t last;
    uint8_t valid;
    uint16_t quiet;
} bhm_gw_tel_log_t;
static bhm_gw_tel_log_t g_tel_log[BHM_ALARM_SLOTS];

static int bhm_gw_tel_log_due(uint8_t node_id, const bhm_telemetry_t *tel)
{
    if (node_id == 0 || node_id >= BHM_ALARM_SLOTS) {
        return 1;
    }
    bhm_gw_tel_log_t *l = &g_tel_log[node_id];
    bhm_telemetry_t cur = *tel;
    cur.seq = 0;
    cur.node_id = 0;

    l->quiet++;
    if (!l->valid || memcmp(&cur, &l->last, sizeof(cur)) != 0 ||
        (l->quiet % BHM_GW_TEL_LOG_PERIOD) == 0) {
        l->last = cur;
        l->valid = 1;
        return 1;
    }
    return 0;
}

static char g_sle_uuid_app_uuid[UUID_LEN_2] = {0x0, 0x0};
static uint8_t g_sle_property_value[OCTET_BIT_LEN] = {0x0, 0x0, 0x0, 0x0, 0x0, 0x0};

static uint8_t g_server_id = 0;
static uint16_t g_service_handle = 0;
static uint16_t g_property_handle = 0;

static sle_announce_seek_callbacks_t g_sle_announce_seek_cbk = {0};
static sle_connection_callbacks_t g_connect_cbk = {0};

static const char *local_name = BHM_GATEWAY_NAME;
static uint8_t adv_handle = SLE_ADV_HANDLE_DEFAULT;
static unsigned char local_addr[SLE_ADDR_LEN] = {0x01, 0x02, 0x03, 0x04, 0x05, 0x07};

static errcode_t set_announce_param(void)
{
    sle_announce_param_t param = {0};
    param.announce_mode = SLE_ANNOUNCE_MODE_CONNECTABLE_SCANABLE;
    param.announce_handle = SLE_ADV_HANDLE_DEFAULT;
    param.announce_gt_role = SLE_ANNOUNCE_ROLE_T_CAN_NEGO;
    param.announce_level = SLE_ANNOUNCE_LEVEL_NORMAL;
    param.announce_channel_map = SLE_ADV_CHANNEL_MAP_DEFAULT;
    param.announce_interval_min = SLE_ADV_INTERVAL_MIN_DEFAULT;
    param.announce_interval_max = SLE_ADV_INTERVAL_MAX_DEFAULT;
    param.conn_interval_min = SLE_CONN_INTV_MIN_DEFAULT;
    param.conn_interval_max = SLE_CONN_INTV_MAX_DEFAULT;
    param.conn_max_latency = SLE_CONN_MAX_LATENCY;
    param.conn_supervision_timeout = SLE_CONN_SUPERVISION_TIMEOUT_DEFAULT;
    param.announce_tx_power = SLE_ADV_TX_POWER;
    param.own_addr.type = 0;

    errcode_t ret = memcpy_s(param.own_addr.addr, SLE_ADDR_LEN, local_addr, SLE_ADDR_LEN);
    if (ret != ERRCODE_SLE_SUCCESS) {
        printf("[%s] addr memcpy fail\n", __FUNCTION__);
        return ret;
    }
    ret = sle_set_announce_param(param.announce_handle, &param);
    if (ret != ERRCODE_SLE_SUCCESS) {
        printf("[%s] set param fail:%x\n", __FUNCTION__, ret);
    }
    return ret;
}

static errcode_t set_announce_data(void)
{
    uint8_t announce_data[SLE_ADV_DATA_LEN_MAX] = {0};
    uint8_t seek_rsp_data[SLE_ADV_DATA_LEN_MAX] = {0};
    sle_announce_data_t data = {0};
    size_t len = sizeof(struct sle_adv_common_value);
    uint16_t idx = 0;
    errcode_t ret;

    struct sle_adv_common_value adv_disc_level = {
        .length = len - 1,
        .type = SLE_ADV_DATA_TYPE_DISCOVERY_LEVEL,
        .value = SLE_ANNOUNCE_LEVEL_NORMAL,
    };
    ret = memcpy_s(&announce_data[idx], SLE_ADV_DATA_LEN_MAX - idx, &adv_disc_level, len);
    if (ret != ERRCODE_SLE_SUCCESS) {
        printf("[%s] adv_disc_level memcpy fail\n", __FUNCTION__);
        return ret;
    }
    idx += len;

    struct sle_adv_common_value adv_access_mode = {
        .length = len - 1,
        .type = SLE_ADV_DATA_TYPE_ACCESS_MODE,
        .value = 0,
    };
    ret = memcpy_s(&announce_data[idx], SLE_ADV_DATA_LEN_MAX - idx, &adv_access_mode, len);
    if (ret != ERRCODE_SLE_SUCCESS) {
        printf("[%s] adv_access_mode memcpy fail\n", __FUNCTION__);
        return ret;
    }
    idx += len;
    data.announce_data = announce_data;
    data.announce_data_len = idx;

    size_t scan_rsp_data_len = sizeof(struct sle_adv_common_value);
    idx = 0;
    struct sle_adv_common_value tx_power_level = {
        .length = scan_rsp_data_len - 1,
        .type = SLE_ADV_DATA_TYPE_TX_POWER_LEVEL,
        .value = SLE_ADV_TX_POWER,
    };
    ret = memcpy_s(seek_rsp_data, SLE_ADV_DATA_LEN_MAX, &tx_power_level, scan_rsp_data_len);
    if (ret != ERRCODE_SLE_SUCCESS) {
        printf("[%s] tx_power_level memcpy fail\n", __FUNCTION__);
        return ret;
    }
    idx += scan_rsp_data_len;

    /* 完整设备名，节点侧据此确认连的是本网关而不是别的 SLE 设备 */
    seek_rsp_data[idx++] = SLE_ADV_DATA_TYPE_COMPLETE_LOCAL_NAME;
    seek_rsp_data[idx++] = strlen(local_name) + 1;
    ret = memcpy_s(&seek_rsp_data[idx], SLE_ADV_DATA_LEN_MAX - idx, local_name, strlen(local_name));
    if (ret != ERRCODE_SLE_SUCCESS) {
        printf("[%s] local_name memcpy fail\n", __FUNCTION__);
        return ret;
    }
    idx += strlen(local_name);
    data.seek_rsp_data = seek_rsp_data;
    data.seek_rsp_data_len = idx;

    ret = sle_set_announce_data(adv_handle, &data);
    if (ret != ERRCODE_SLE_SUCCESS) {
        printf("[%s] set announce data fail:%x\n", __FUNCTION__, ret);
    }
    return ret;
}

static errcode_t announce_seek_register_callbacks(void)
{
    g_sle_announce_seek_cbk.sle_enable_cb = sle_client_sle_enable_cbk;
    g_sle_announce_seek_cbk.announce_enable_cb = sle_announce_enable_cbk;
    g_sle_announce_seek_cbk.announce_disable_cb = sle_announce_disable_cbk;
    g_sle_announce_seek_cbk.announce_terminal_cb = sle_announce_terminal_cbk;
    return sle_announce_seek_register_callbacks(&g_sle_announce_seek_cbk);
}

static errcode_t connection_register_callbacks(void)
{
    g_connect_cbk.connect_state_changed_cb = sle_connect_state_changed_cbk;
    g_connect_cbk.pair_complete_cb = sle_pair_complete_cbk;
    return sle_connection_register_callbacks(&g_connect_cbk);
}

static errcode_t sle_ssaps_register_callbacks(void)
{
    ssaps_callbacks_t ssaps_cbk = {0};
    ssaps_cbk.add_service_cb = ssaps_add_service_cbk;
    ssaps_cbk.add_property_cb = ssaps_add_property_cbk;
    ssaps_cbk.add_descriptor_cb = ssaps_add_descriptor_cbk;
    ssaps_cbk.start_service_cb = ssaps_start_service_cbk;
    ssaps_cbk.delete_all_service_cb = ssaps_delete_all_service_cbk;
    ssaps_cbk.mtu_changed_cb = ssaps_mtu_changed_cbk;
    ssaps_cbk.read_request_cb = ssaps_read_request_cbk;
    ssaps_cbk.write_request_cb = ssaps_write_request_cbk;
    return ssaps_register_callbacks(&ssaps_cbk);
}

static errcode_t sle_uuid_server_service_add(void)
{
    sle_uuid_t service_uuid = {0};
    sle_uuid_setu2(BHM_UUID_SERVER_SERVICE, &service_uuid);
    errcode_t ret = ssaps_add_service_sync(g_server_id, &service_uuid, 1, &g_service_handle);
    if (ret != ERRCODE_SLE_SUCCESS) {
        printf("[%s] add service fail:%x\n", __FUNCTION__, ret);
        return ERRCODE_SLE_FAIL;
    }
    return ERRCODE_SLE_SUCCESS;
}

static errcode_t sle_uuid_server_property_add(void)
{
    ssaps_property_info_t property = {0};
    ssaps_desc_info_t descriptor = {0};
    uint8_t ntf_value[] = {0x01, 0x00};

    property.permissions = SSAP_PERMISSION_READ | SSAP_PERMISSION_WRITE;
    property.operate_indication = SSAP_OPERATE_INDICATION_BIT_READ | SSAP_OPERATE_INDICATION_BIT_WRITE |
                                  SSAP_OPERATE_INDICATION_BIT_NOTIFY;
    sle_uuid_setu2(BHM_UUID_SERVER_NTF_REPORT, &property.uuid);

    property.value = (uint8_t *)osal_vmalloc(sizeof(g_sle_property_value));
    if (property.value == NULL) {
        printf("[%s] property mem fail\n", __FUNCTION__);
        return ERRCODE_SLE_FAIL;
    }
    if (memcpy_s(property.value, sizeof(g_sle_property_value), g_sle_property_value,
                 sizeof(g_sle_property_value)) != EOK) {
        printf("[%s] property mem cpy fail\n", __FUNCTION__);
        osal_vfree(property.value);
        return ERRCODE_SLE_FAIL;
    }

    errcode_t ret = ssaps_add_property_sync(g_server_id, g_service_handle, &property, &g_property_handle);
    if (ret != ERRCODE_SLE_SUCCESS) {
        printf("[%s] add property fail:%x\n", __FUNCTION__, ret);
        osal_vfree(property.value);
        return ERRCODE_SLE_FAIL;
    }

    descriptor.permissions = SSAP_PERMISSION_READ | SSAP_PERMISSION_WRITE;
    descriptor.type = SSAP_DESCRIPTOR_CLIENT_CONFIGURATION;
    descriptor.operate_indication = SSAP_OPERATE_INDICATION_BIT_READ | SSAP_OPERATE_INDICATION_BIT_WRITE;
    descriptor.value = ntf_value;
    descriptor.value_len = sizeof(ntf_value);

    ret = ssaps_add_descriptor_sync(g_server_id, g_service_handle, g_property_handle, &descriptor);
    if (ret != ERRCODE_SLE_SUCCESS) {
        printf("[%s] add descriptor fail:%x\n", __FUNCTION__, ret);
    }

    osal_vfree(property.value);
    return (ret == ERRCODE_SLE_SUCCESS) ? ERRCODE_SLE_SUCCESS : ERRCODE_SLE_FAIL;
}

static errcode_t sle_server_add(void)
{
    sle_uuid_t app_uuid = {0};
    app_uuid.len = sizeof(g_sle_uuid_app_uuid);
    if (memcpy_s(app_uuid.uuid, app_uuid.len, g_sle_uuid_app_uuid, sizeof(g_sle_uuid_app_uuid)) != EOK) {
        return ERRCODE_SLE_FAIL;
    }

    errcode_t ret = ssaps_register_server(&app_uuid, &g_server_id);
    if (ret != ERRCODE_SLE_SUCCESS) {
        printf("[%s] register server fail:%x\n", __FUNCTION__, ret);
        return ERRCODE_SLE_FAIL;
    }
    if (sle_uuid_server_service_add() != ERRCODE_SLE_SUCCESS) {
        ssaps_unregister_server(g_server_id);
        return ERRCODE_SLE_FAIL;
    }
    if (sle_uuid_server_property_add() != ERRCODE_SLE_SUCCESS) {
        ssaps_unregister_server(g_server_id);
        return ERRCODE_SLE_FAIL;
    }

    ret = ssaps_start_service(g_server_id, g_service_handle);
    if (ret != ERRCODE_SLE_SUCCESS) {
        printf("[%s] start service fail:%x\n", __FUNCTION__, ret);
        return ERRCODE_SLE_FAIL;
    }
    printf("[%s] server_id:%x service:%x property:%x\n", __FUNCTION__, g_server_id, g_service_handle,
           g_property_handle);
    return ERRCODE_SLE_SUCCESS;
}

static int bhm_notify_conn(uint16_t conn_id, const uint8_t *frame, uint16_t frame_len)
{
    ssaps_ntf_ind_t param = {0};
    param.handle = g_property_handle;
    param.type = SSAP_PROPERTY_TYPE_VALUE;
    param.value_len = frame_len;
    param.value = (uint8_t *)frame;
    return ssaps_notify_indicate(g_server_id, conn_id, &param);
}

int bhm_gateway_send_node(uint8_t node_id, uint8_t type, const uint8_t *payload, uint8_t payload_len)
{
    uint8_t frame[BHM_FRAME_MAX_LEN];
    int frame_len = bhm_frame_pack(frame, sizeof(frame), node_id, type, payload, payload_len);
    if (frame_len < 0) {
        return ERRCODE_FAIL;
    }

    uint16_t conn_id = bhm_node_conn_id_of(node_id);
    if (conn_id == BHM_CONN_ID_INVALID) {
        printf("[%s] node_id:%d not online\n", __FUNCTION__, node_id);
        return ERRCODE_FAIL;
    }

    int ret = bhm_notify_conn(conn_id, frame, (uint16_t)frame_len);
    if (ret == ERRCODE_SUCC) {
        bhm_node_on_tx(bhm_node_find_id(node_id));
    } else {
        printf("[%s] notify node_id:%d fail:%x\n", __FUNCTION__, node_id, ret);
    }
    return ret;
}

int bhm_gateway_broadcast(uint8_t type, const uint8_t *payload, uint8_t payload_len)
{
    uint8_t frame[BHM_FRAME_MAX_LEN];
    int frame_len = bhm_frame_pack(frame, sizeof(frame), 0, type, payload, payload_len);
    if (frame_len < 0) {
        return ERRCODE_FAIL;
    }

    int fail = 0;
    for (int i = 0; i < BHM_MAX_NODES; i++) {
        uint16_t conn_id = bhm_node_conn_id_at(i);
        if (conn_id == BHM_CONN_ID_INVALID) {
            continue;
        }
        if (bhm_notify_conn(conn_id, frame, (uint16_t)frame_len) != ERRCODE_SUCC) {
            fail++;
            continue;
        }
        bhm_node_on_tx(i);
    }
    return (fail == 0) ? ERRCODE_SUCC : ERRCODE_FAIL;
}

static void bhm_gateway_alarm_publish(uint8_t node_id, const bhm_alarm_result_t *res)
{
    if (node_id == 0 || node_id >= BHM_ALARM_SLOTS || res == NULL || res->ch < 0) {
        return;
    }
    bhm_alarm_t out = {0};
    out.node_id = node_id;
    out.alarm_type = res->alarm_type;
    out.level = res->level;
    /* 告警帧的 value 是 int16，裂缝 0.01mm 单位下 327mm 才到头，够用；
     * 但别把原始 ADC mV（约 3300）也塞进来，那会把量程白扔一半。 */
    int32_t v = res->value;
    if (v > 32767) {
        v = 32767;
    } else if (v < -32768) {
        v = -32768;
    }
    out.value = (int16_t)v;
    printf("[bhm] alarm id:%d type:%02x level:%d ch:%s value:%d\n", node_id, out.alarm_type,
           out.level, bhm_alarm_ch_name(res->ch), (int)out.value);
    bhm_mqtt_publish_alarm(&out);
}

/*
 * 节点掉线告警。BHM_ALARM_NODE_OFF 从协议定下来就没发过，这里补上。
 * 由 bhm_node_poll_timeout 放锁后回调进来，所以可以放心调 MQTT 队列。
 * 掉线是 L3：网关已经 15s 收不到它任何报文，比任何传感器超阈都严重。
 */
static void bhm_gateway_on_node_offline(uint8_t node_id)
{
    if (node_id == 0 || node_id >= BHM_ALARM_SLOTS) {
        return;
    }
    /* 由 bhm_node_poll_timeout 放锁后回调进来，每次 ONLINE->OFFLINE 只来一次，
     * 所以这里不用去重——节点回来后遥测会把 FSM 带着继续跑。 */
    bhm_alarm_t out = {0};
    out.node_id = node_id;
    out.alarm_type = BHM_ALARM_NODE_OFF;
    out.level = BHM_ALARM_LEVEL_MAX;
    out.value = 0;
    printf("[bhm] alarm id:%d type:%02x level:%d node offline\n", node_id, out.alarm_type,
           out.level);
    bhm_mqtt_publish_alarm(&out);
}

void bhm_gateway_on_frame(int slot, const bhm_frame_t *frame)
{
    if (frame == NULL || slot < 0 || slot >= BHM_MAX_NODES) {
        return;
    }

    switch (frame->type) {
        case BHM_MSG_REGISTER: {
            if (frame->len < sizeof(bhm_register_t)) {
                printf("[bhm] register frame too short:%d\n", frame->len);
                return;
            }
            bhm_register_t reg;
            if (memcpy_s(&reg, sizeof(reg), frame->payload, sizeof(reg)) != EOK) {
                return;
            }
            if (bhm_node_register(slot, reg.node_id, reg.hw_type, reg.fw_ver) != 0) {
                printf("[bhm] register rejected, slot:%d node_id:%d\n", slot, reg.node_id);
                return;
            }
            printf("[bhm] node online slot:%d id:%d hw:%02x fw:%02x\n", slot, reg.node_id, reg.hw_type,
                   reg.fw_ver);
            /* 登记为待声明子设备，MQTT 任务连上平台后统一发 sub_devices/add */
            bhm_mqtt_note_node(reg.node_id, reg.hw_type);
            return;
        }
        case BHM_MSG_HEARTBEAT:
            return;
        case BHM_MSG_TELEMETRY: {
            if (frame->len < sizeof(bhm_telemetry_t)) {
                printf("[bhm] telemetry frame too short:%d\n", frame->len);
                return;
            }
            bhm_telemetry_t tel;
            if (memcpy_s(&tel, sizeof(tel), frame->payload, sizeof(tel)) != EOK) {
                return;
            }
            if (bhm_gw_tel_log_due(tel.node_id, &tel)) {
                printf("[bhm] tel id:%d seq:%d pitch:%d roll:%d vib:%u crack:%u crack2:%u temp:%d hum:%u light:%u smk:%d flags:%02x\n",
                       tel.node_id, tel.seq, tel.tilt_pitch, tel.tilt_roll, tel.vibration, tel.crack_width,
                       tel.crack_width2, tel.temperature, tel.humidity, tel.light,
                       (tel.flags & BHM_FLAG_SMOKE) ? 1 : 0, tel.flags);
            }
            /*
             * 上云走 bhm_mqtt 队列，阈值判定也挂这里。
             * 跑的是和节点同一份 FSM（bhm_alarm.c 两端共用）。
             *
             * 告警上报口径（2026-11-12 按需求改）：**只在首次触发时上报一次**。
             * 判定前先记下该节点上一帧的档位，只有"从 0（正常）跳进告警"那一刻
             * 才发 alarm 报文；之后持续超阈、甚至从 L1 升到 L2 都不再推，
             * 避免平台消息刷屏。恢复后再次触发会重新算一次。
             * 这一步是纯计算加一次非阻塞队列 push，和旁边那句 publish_telemetry 同等安全。
             */
            if (tel.node_id > 0 && tel.node_id < BHM_ALARM_SLOTS) {
                bhm_alarm_result_t res;
                uint8_t prev_lv = g_alarm_st[tel.node_id].level;

                /*
                 * 振动标志是"近 30 秒内有冲击"的保持值（节点侧 API 约定）。
                 * 直接喂给 FSM，网关蜂鸣器会跟着响满 30 秒——需求要的是
                 * "数据保持 30 秒，不是响 30 秒"。所以只把 0→1 那一帧当作
                 * 一次冲击喂进去，后面的保持帧一律按"没振动"处理。
                 */
                uint8_t vib_now = (tel.flags & BHM_FLAG_VIB) ? 1u : 0u;
                bhm_telemetry_t ev = tel;
                if (vib_now != 0 && g_vib_prev[tel.node_id] == 0) {
                    ev.flags |= BHM_FLAG_VIB;
                } else {
                    ev.flags &= (uint8_t)~(uint8_t)BHM_FLAG_VIB;
                }
                g_vib_prev[tel.node_id] = vib_now;

                bhm_alarm_eval(bhm_node_hw_type_at(slot), &ev, BHM_GW_TEL_PERIOD_MS,
                               &g_alarm_st[tel.node_id], NULL, &res);
                if (res.level > 0 && prev_lv == 0) {
                    bhm_gateway_alarm_publish(tel.node_id, &res);
                }
                /*
                 * 屏幕和蜂鸣器也要这份判定结果。必须每次遥测都喂，
                 * 不能只在 rise 时喂——rise 是边沿，档位从 L2 掉回 L1 时
                 * rise 仍然是 1，但档位回落时不喂，屏上会一直挂着最高档。
                 * 这里是纯结构体拷贝，不碰硬件、不加锁。
                 */
                bhm_gw_ui_note_alarm(tel.node_id, &res);
            }
            bhm_mqtt_publish_telemetry(&tel);
            return;
        }
        case BHM_MSG_ALARM: {
            if (frame->len < sizeof(bhm_alarm_t)) {
                printf("[bhm] alarm frame too short:%d\n", frame->len);
                return;
            }
            bhm_alarm_t alarm;
            if (memcpy_s(&alarm, sizeof(alarm), frame->payload, sizeof(alarm)) != EOK) {
                return;
            }
            printf("[bhm] alarm id:%d type:%02x level:%d value:%d\n", alarm.node_id, alarm.alarm_type,
                   alarm.level, alarm.value);
            bhm_mqtt_publish_alarm(&alarm);
            return;
        }
        default:
            printf("[bhm] unknown frame type:%02x len:%d\n", frame->type, frame->len);
            return;
    }
}

static void *bhm_gateway_task(const char *arg)
{
    unused(arg);

    if (bhm_node_mgr_init() != 0) {
        printf("[%s] node mgr init failed\n", __FUNCTION__);
        return NULL;
    }

    for (int i = 0; i < BHM_ALARM_SLOTS; i++) {
        bhm_alarm_state_init(&g_alarm_st[i]);
    }
    /* 掉线告警的唯一入口：poll_timeout 放锁后回调进来 */
    (void)bhm_node_set_offline_cb(bhm_gateway_on_node_offline);

    /*
     * 本地声光界面。放在 SLE 使能之前：蜂鸣器自检要先听个响，
     * 而且后面 sle_server_add 失败会直接 return，屏和蜂鸣器不能跟着不上。
     * 屏幕不在位上只打日志，不影响 SLE 和 MQTT。
     */
    (void)bhm_gw_ui_init();

    if (enable_sle() != ERRCODE_SUCC) {
        printf("[%s] enable sle failed\n", __FUNCTION__);
        return NULL;
    }
    (void)announce_seek_register_callbacks();
    (void)connection_register_callbacks();
    (void)sle_ssaps_register_callbacks();

    if (sle_server_add() != ERRCODE_SLE_SUCCESS) {
        printf("[%s] sle_server_add failed\n", __FUNCTION__);
        return NULL;
    }

    sle_addr_t local = {0};
    (void)memcpy_s(local.addr, SLE_ADDR_LEN, local_addr, SLE_ADDR_LEN);
    local.type = 0;
    (void)sle_set_local_addr(&local);
    (void)sle_set_local_name((const uint8_t *)local_name, strlen(local_name));

    (void)set_announce_param();
    (void)set_announce_data();

    if (sle_start_announce(adv_handle) != ERRCODE_SLE_SUCCESS) {
        printf("[%s] start announce failed\n", __FUNCTION__);
        return NULL;
    }
    printf("[bhm] gateway up, name:%s max_nodes:%d\n", local_name, BHM_MAX_NODES);

    /* 北向通道独立任务，SLE 建链失败不影响它重试，反之亦然 */
    (void)bhm_mqtt_start();

    uint32_t tick = 0;
    while (1) {
        tick += BHM_LOOP_PERIOD_MS;
        /*
         * 顺序有讲究：先判离线，再刷屏。这样同一轮里刚掉线的节点
         * 当期就能以 L3 占屏，不用再等一个节拍。
         */
        int offline = bhm_node_poll_timeout();
        if (offline > 0) {
            printf("[bhm] %d node(s) went offline\n", offline);
        }
        if ((tick % BHM_DUMP_PERIOD_MS) == 0) {
            bhm_node_dump();
        }
        bhm_gw_ui_poll();
        osal_msleep(BHM_LOOP_PERIOD_MS);
    }
    return NULL;
}

static void bhm_gateway_entry(void)
{
    osal_task *task_handle = NULL;
    osal_kthread_lock();
    task_handle = osal_kthread_create((osal_kthread_handler)bhm_gateway_task, 0, "bhm_gateway_task",
                                      BHM_TASK_STACK_SIZE);
    if (task_handle != NULL) {
        (void)osal_kthread_set_priority(task_handle, BHM_TASK_PRIO);
        osal_kfree(task_handle);
    }
    osal_kthread_unlock();
}

app_run(bhm_gateway_entry);
