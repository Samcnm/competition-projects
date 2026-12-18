#include "callbacks.h"
#include "bhm_node.h"
#include "../sle_06_bhm_gateway/bhm_protocol.h"
#include "common_def.h"
#include "soc_osal.h"
#include "securec.h"
#include "sle_connection_manager.h"
#include "sle_ssap_client.h"
#include "sle_device_discovery.h"
#include "sle_errcode.h"

#define BHM_UUID_INDEX_14 14
#define BHM_UUID_INDEX_15 15

static uint16_t g_service_start_hdl = 0;
static uint16_t g_service_end_hdl = 0;

/* ============= 设备公开 / 扫描 ============= */

void sle_client_sle_enable_cbk(errcode_t status)
{
    unused(status);
    printf("SLE enable.\n");
}

void sle_client_seek_enable_cbk(errcode_t status)
{
    printf("[%s] status:%x\n", __FUNCTION__, status);
}

/*
 * 扫描到广播包后按完整本地名认门。网关在扫描响应里放了 BHM_GW_NAME，
 * 这里用 strstr 而不是精确比对，是为了兼容厂商自定义数据段的填充差异。
 */
void sle_client_seek_result_info_cbk(sle_seek_result_info_t *seek_result_data)
{
    if (seek_result_data == NULL || seek_result_data->data == NULL) {
        return;
    }
    if (strstr((const char *)seek_result_data->data, BHM_GW_NAME) == NULL) {
        return;
    }

    printf("[%s] gw found, addr:%02x:**:**:**:%02x:%02x\n", __FUNCTION__, seek_result_data->addr.addr[0],
           seek_result_data->addr.addr[4], seek_result_data->addr.addr[5]);

    sle_connect_remote_device(&seek_result_data->addr);
    /* 连上以后由连接回调决定是否重新扫描，这里先停掉避免重复连接 */
    sle_stop_seek();
}

void sle_client_seek_disable_cbk(errcode_t status)
{
    printf("[%s] status:%x\n", __FUNCTION__, status);
}

/* ============= 连接管理 ============= */

/*
 * 断开时把发现结果和注册标记全部清掉。不清的话重连会拿着上一个连接的
 * 特征句柄往新连接上写，网关那头收到的是陌生 conn_id，直接丢弃。
 */
void sle_client_connect_state_changed_cbk(uint16_t conn_id, const sle_addr_t *addr, sle_acb_state_t conn_state,
                                          sle_pair_state_t pair_state, sle_disc_reason_t disc_reason)
{
    unused(pair_state);
    unused(disc_reason);

    printf("[%s] conn_id:0x%02x, state:0x%x\n", __FUNCTION__, conn_id, conn_state);
    if (addr != NULL) {
        printf("[%s] addr:%02x:**:**:**:%02x:%02x\n", __FUNCTION__, addr->addr[0], addr->addr[4], addr->addr[5]);
    }

    if (conn_state == SLE_ACB_STATE_CONNECTED) {
        g_conn_id = conn_id;
        g_ready = 0;
        g_registered = 0;
        g_property_handle = 0;
        g_service_start_hdl = 0;
        g_service_end_hdl = 0;

        ssap_exchange_info_t info = {0};
        info.mtu_size = BHM_MTU_SIZE_DEFAULT;
        info.version = 1;
        ssapc_exchange_info_req(0, conn_id, &info);
    } else if (conn_state == SLE_ACB_STATE_DISCONNECTED) {
        printf("[%s] gw lost, rescan\n", __FUNCTION__);
        g_ready = 0;
        g_registered = 0;
        g_property_handle = 0;
        bhm_node_start_seek();
    }
}

void sle_sample_pair_complete_cbk(uint16_t conn_id, const sle_addr_t *addr, errcode_t status)
{
    printf("[%s] conn_id:0x%02x, status:%x\n", __FUNCTION__, conn_id, status);
    if (addr == NULL) {
        return;
    }
    printf("[%s] addr:%02x:**:**:**:%02x:%02x\n", __FUNCTION__, addr->addr[0], addr->addr[4], addr->addr[5]);

    if (status == ERRCODE_SUCC) {
        ssap_exchange_info_t info = {0};
        info.mtu_size = BHM_MTU_SIZE_DEFAULT;
        info.version = 1;
        ssapc_exchange_info_req(0, conn_id, &info);
    }
}

void sle_sample_update_req_cb(uint16_t conn_id, errcode_t status, const sle_connection_param_update_req_t *param)
{
    unused(conn_id);
    unused(status);
    printf("[%s] interval_min:%02x interval_max:%02x\n", __FUNCTION__, param->interval_min,
           param->interval_max);
}

void sle_sample_update_cb(uint16_t conn_id, errcode_t status, const sle_connection_param_update_evt_t *param)
{
    unused(status);
    printf("[%s] conn_id:0x%02x interval:%02x\n", __FUNCTION__, conn_id, param->interval);
}

void sle_sample_read_rssi_cb(uint16_t conn_id, int8_t rssi, errcode_t status)
{
    unused(conn_id);
    unused(status);
    printf("[%s] rssi:%d dbm\n", __FUNCTION__, rssi);
}

/* ============= SSAP 客户端 ============= */

/* MTU 交换完成才开始服务发现，顺序不能颠倒 */
void sle_client_exchange_info_cb(uint8_t client_id, uint16_t conn_id, ssap_exchange_info_t *param, errcode_t status)
{
    printf("[%s] client_id:%d conn_id:0x%02x mtu:%d status:%x\n", __FUNCTION__, client_id, conn_id,
           param->mtu_size, status);

    ssapc_find_structure_param_t find_param = {0};
    find_param.type = SSAP_FIND_TYPE_PRIMARY_SERVICE;
    find_param.start_hdl = 1;
    find_param.end_hdl = 0xFFFF;
    ssapc_find_structure(client_id, conn_id, &find_param);
}

void sle_client_find_structure_cb(uint8_t client_id, uint16_t conn_id, ssapc_find_service_result_t *service,
                                  errcode_t status)
{
    unused(client_id);
    printf("[%s] conn_id:0x%02x status:%x hdl:[0x%02x,0x%02x] uuid_len:%d\n", __FUNCTION__, conn_id, status,
           service->start_hdl, service->end_hdl, service->uuid.len);

    if (service->uuid.len == UUID_16BIT_LEN) {
        printf("[%s] svc uuid:%02x%02x\n", __FUNCTION__, service->uuid.uuid[BHM_UUID_INDEX_14],
               service->uuid.uuid[BHM_UUID_INDEX_15]);
    }

    g_service_start_hdl = service->start_hdl;
    g_service_end_hdl = service->end_hdl;
}

void sle_client_find_structure_cmp_cb(uint8_t client_id, uint16_t conn_id,
                                      ssapc_find_structure_result_t *structure_result, errcode_t status)
{
    printf("[%s] conn_id:0x%02x type:%02x status:%x\n", __FUNCTION__, conn_id, structure_result->type, status);

    /* 主服务枚举完成后，在刚拿到的句柄区间里找特征 */
    if (structure_result->type == SSAP_FIND_TYPE_PRIMARY_SERVICE) {
        ssapc_find_structure_param_t find_param = {0};
        find_param.type = SSAP_FIND_TYPE_PROPERTY;
        find_param.start_hdl = g_service_start_hdl;
        find_param.end_hdl = g_service_end_hdl;
        ssapc_find_structure(client_id, conn_id, &find_param);
    }
}

void sle_client_find_property_cb(uint8_t client_id, uint16_t conn_id, ssapc_find_property_result_t *property,
                                 errcode_t status)
{
    unused(client_id);
    printf("[%s] conn_id:0x%02x handle:0x%02x operate_ind:%08x status:%x\n", __FUNCTION__, conn_id,
           property->handle, property->operate_indication, status);

    if (property->uuid.len == UUID_16BIT_LEN) {
        printf("[%s] prop uuid:%02x%02x\n", __FUNCTION__, property->uuid.uuid[BHM_UUID_INDEX_14],
               property->uuid.uuid[BHM_UUID_INDEX_15]);
    }

    /* 网关只注册了一个特征，拿到句柄即可开始上报 */
    if (property->handle != 0) {
        g_property_handle = property->handle;
        g_ready = 1;
    }
}

void sle_client_write_cfm_cb(uint8_t client_id, uint16_t conn_id, ssapc_write_result_t *write_result,
                             errcode_t status)
{
    unused(client_id);
    printf("[%s] conn_id:0x%02x handle:0x%02x type:%02x status:%x\n", __FUNCTION__, conn_id, write_result->handle,
           write_result->type, status);
}

void sle_client_read_cfm_cb(uint8_t client_id, uint16_t conn_id, ssapc_handle_value_t *read_data, errcode_t status)
{
    unused(client_id);
    printf("[%s] conn_id:0x%02x handle:0x%02x len:%d status:%x\n", __FUNCTION__, conn_id, read_data->handle,
           read_data->data_len, status);
}

/* ============= 网关下行 ============= */

/* 网关下行帧解析状态。解析器遇不到 SOF 就自行丢弃，零初始化即可自愈 */
static bhm_parser_t g_downlink_parser;

void sle_notification_cb(uint8_t client_id, uint16_t conn_id, ssapc_handle_value_t *data, errcode_t status)
{
    unused(client_id);
    unused(conn_id);
    unused(status);

    if (data == NULL || data->data == NULL || data->data_len == 0) {
        return;
    }

    for (uint16_t i = 0; i < data->data_len; i++) {
        bhm_frame_t frame;
        int ret = bhm_parser_feed(&g_downlink_parser, data->data[i], &frame);
        if (ret < 0) {
            printf("[%s] downlink frame dropped\n", __FUNCTION__);
            continue;
        }
        if (ret == 0) {
            continue;
        }
        /* 广播帧 node_id 为 0，单播帧必须命中本节点，否则是别的节点的指令 */
        if (frame.node_id != 0 && frame.node_id != BHM_NODE_ID) {
            printf("[%s] frame targets node %d, ignore\n", __FUNCTION__, frame.node_id);
            continue;
        }
        bhm_node_on_frame(frame.type, frame.payload, frame.len);
    }
}

void sle_indication_cb(uint8_t client_id, uint16_t conn_id, ssapc_handle_value_t *data, errcode_t status)
{
    unused(client_id);
    unused(conn_id);
    unused(status);

    if (data == NULL || data->data == NULL || data->data_len == 0) {
        return;
    }

    printf("[%s] recv %d bytes\n", __FUNCTION__, data->data_len);
}
