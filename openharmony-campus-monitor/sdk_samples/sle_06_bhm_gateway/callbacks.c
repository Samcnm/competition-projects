#include "callbacks.h"
#include "bhm_gateway.h"
#include "bhm_node_mgr.h"
#include "common_def.h"
#include "soc_osal.h"
#include "sle_device_discovery.h"
#include "securec.h"
#include "sle_errcode.h"
#include "sle_connection_manager.h"
#include "sle_ssap_server.h"

#define BHM_UUID_INDEX_14 14
#define BHM_UUID_INDEX_15 15

static uint8_t g_sle_base[] = {0x37, 0xBE, 0xA8, 0x80, 0xFC, 0x70, 0x11, 0xEA,
                               0xB7, 0x20, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};

/* ============= 广播回调 ============= */

void sle_client_sle_enable_cbk(errcode_t status)
{
    unused(status);
    printf("SLE enable.\n");
}

void sle_announce_enable_cbk(uint32_t announce_id, errcode_t status)
{
    printf("[%s] id:%02x, state:%x\n", __FUNCTION__, announce_id, status);
}

void sle_announce_disable_cbk(uint32_t announce_id, errcode_t status)
{
    printf("[%s] id:%02x, state:%x\n", __FUNCTION__, announce_id, status);
}

void sle_announce_terminal_cbk(uint32_t announce_id)
{
    printf("[%s] id:%02x\n", __FUNCTION__, announce_id);
    /*
     * 星闪在连接建立后会自动终止广播，官方例程到这里只打印不处理，
     * 于是第一个节点一连上网关就停止可见，后续节点扫不到它，全网同时只能挂一个。
     * 这里只要节点表还有空槽就重新开播，让网关带着连接期间持续可被发现。
     */
    if (bhm_node_linked_count() < BHM_MAX_NODES) {
        if (sle_start_announce(SLE_ADV_HANDLE_DEFAULT) != ERRCODE_SLE_SUCCESS) {
            printf("[%s] restart announce fail\n", __FUNCTION__);
        }
    }
}

/* ============= 连接管理回调 ============= */

/*
 * 与官方例程最大的差别就在这里：官方只把 conn_id 存进单个全局变量，
 * 第二个节点接入会顶掉第一个。这里改为登记进节点表，每个 conn_id 独立成槽。
 */
void sle_connect_state_changed_cbk(uint16_t conn_id, const sle_addr_t *addr, sle_acb_state_t conn_state,
                                   sle_pair_state_t pair_state, sle_disc_reason_t disc_reason)
{
    unused(pair_state);

    printf("[%s] conn_id:0x%02x, conn_state:0x%x, disc_reason:0x%x\n", __FUNCTION__, conn_id, conn_state,
           disc_reason);
    if (addr != NULL) {
        printf("[%s] addr:%02x:**:**:**:%02x:%02x\n", __FUNCTION__, addr->addr[0], addr->addr[4], addr->addr[5]);
    }

    if (conn_state == SLE_ACB_STATE_CONNECTED) {
        if (bhm_node_link(conn_id, (addr != NULL) ? addr->addr : NULL) < 0) {
            /* 节点表满：拒绝继续接入，避免静默丢数据 */
            printf("[%s] node table full, conn_id:%x\n", __FUNCTION__, conn_id);
            return;
        }
    } else if (conn_state == SLE_ACB_STATE_DISCONNECTED) {
        bhm_node_unlink(conn_id);
        /* 重新进入广播，等待该节点重连或新节点接入 */
        if (sle_start_announce(SLE_ADV_HANDLE_DEFAULT) != ERRCODE_SLE_SUCCESS) {
            printf("[%s] restart announce fail\n", __FUNCTION__);
        }
    }
}

void sle_pair_complete_cbk(uint16_t conn_id, const sle_addr_t *addr, errcode_t status)
{
    printf("[%s] conn_id:%02x, status:%x\n", __FUNCTION__, conn_id, status);
    if (addr != NULL) {
        printf("[%s] addr:%02x:**:**:**:%02x:%02x\n", __FUNCTION__, addr->addr[0], addr->addr[4], addr->addr[5]);
    }
}

/* ============= SSAPS 服务端回调 ============= */

void ssaps_mtu_changed_cbk(uint8_t server_id, uint16_t conn_id, ssap_exchange_info_t *mtu_size, errcode_t status)
{
    printf("[%s] server_id:%d, conn_id:%d, mtu:%d, status:%d\n", __FUNCTION__, server_id, conn_id,
           mtu_size->mtu_size, status);
}

void ssaps_start_service_cbk(uint8_t server_id, uint16_t handle, errcode_t status)
{
    printf("[%s] server_id:%d, handle:%x, status:%x\n", __FUNCTION__, server_id, handle, status);
}

void ssaps_add_service_cbk(uint8_t server_id, sle_uuid_t *uuid, uint16_t handle, errcode_t status)
{
    printf("[%s] server_id:%x, handle:%x, status:%x\n", __FUNCTION__, server_id, handle, status);
    sle_uuid_print(uuid);
}

void ssaps_add_property_cbk(uint8_t server_id, sle_uuid_t *uuid, uint16_t service_handle, uint16_t handle,
                            errcode_t status)
{
    printf("[%s] server_id:%x, service_handle:%x, handle:%x, status:%x\n", __FUNCTION__, server_id,
           service_handle, handle, status);
    sle_uuid_print(uuid);
}

void ssaps_add_descriptor_cbk(uint8_t server_id, sle_uuid_t *uuid, uint16_t service_handle,
                              uint16_t property_handle, errcode_t status)
{
    printf("[%s] server_id:%x, service_handle:%x, property_handle:%x, status:%x\n", __FUNCTION__, server_id,
           service_handle, property_handle, status);
    sle_uuid_print(uuid);
}

void ssaps_delete_all_service_cbk(uint8_t server_id, errcode_t status)
{
    printf("[%s] server_id:%x, status:%x\n", __FUNCTION__, server_id, status);
}

void ssaps_read_request_cbk(uint8_t server_id, uint16_t conn_id, ssaps_req_read_cb_t *read_cb_para,
                            errcode_t status)
{
    printf("[%s] server_id:%x, conn_id:%x, handle:%x, status:%x\n", __FUNCTION__, server_id, conn_id,
           read_cb_para->handle, status);
}

/*
 * 节点上报数据的唯一入口。按 conn_id 找到对应槽位，字节流交给该节点自己的解析器，
 * 解出的帧再送业务层。多个节点并发上报时互不影响，因为解析状态是按槽位隔离的。
 */
void ssaps_write_request_cbk(uint8_t server_id, uint16_t conn_id, ssaps_req_write_cb_t *write_cb_para,
                             errcode_t status)
{
    unused(server_id);
    unused(status);

    if (write_cb_para == NULL || write_cb_para->value == NULL || write_cb_para->length == 0) {
        return;
    }

    int slot = bhm_node_find_conn(conn_id);
    if (slot < 0) {
        /* 连接建立回调里没登记上就会走到这里，属于异常，必须打印出来便于定位 */
        printf("[%s] unknown conn_id:%x, drop %d bytes\n", __FUNCTION__, conn_id, write_cb_para->length);
        return;
    }

    bhm_node_feed(slot, write_cb_para->value, write_cb_para->length, bhm_gateway_on_frame);
}

/* ============= UUID 辅助 ============= */

void encode2byte_little(uint8_t *ptr, uint16_t data)
{
    *(ptr + 1) = (uint8_t)(data >> 0x8); /* 高字节在后 */
    *(ptr) = (uint8_t)(data);            /* 低字节在前 */
}

void sle_uuid_set_base(sle_uuid_t *out)
{
    if (out == NULL) {
        return;
    }
    if (memcpy_s(out->uuid, SLE_UUID_LEN, g_sle_base, SLE_UUID_LEN) != EOK) {
        printf("[%s] memcpy fail\n", __FUNCTION__);
        out->len = 0;
        return;
    }
    out->len = UUID_LEN_2;
}

void sle_uuid_setu2(uint16_t u2, sle_uuid_t *out)
{
    if (out == NULL) {
        return;
    }
    sle_uuid_set_base(out);
    out->len = UUID_LEN_2;
    encode2byte_little(&out->uuid[BHM_UUID_INDEX_14], u2);
}

void sle_uuid_print(sle_uuid_t *uuid)
{
    printf("[%s] ", __FUNCTION__);
    if (uuid == NULL) {
        printf("uuid is null\n");
        return;
    }
    if (uuid->len == UUID_16BIT_LEN) {
        printf("uuid: %02x %02x.\n", uuid->uuid[BHM_UUID_INDEX_14], uuid->uuid[BHM_UUID_INDEX_15]);
    } else if (uuid->len == UUID_128BIT_LEN) {
        for (size_t i = 0; i < UUID_128BIT_LEN; i++) {
            printf("0x%02x ", uuid->uuid[i]);
        }
        printf("\n");
    }
}
