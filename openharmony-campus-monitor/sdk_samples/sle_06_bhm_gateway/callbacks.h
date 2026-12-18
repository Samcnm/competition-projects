#ifndef BHM_GATEWAY_CALLBACKS_H
#define BHM_GATEWAY_CALLBACKS_H

#include <stdint.h>
#include "sle_common.h"
#include "sle_connection_manager.h"
#include "sle_ssap_server.h"

/* ---- 广播 / 扫描回调 ---- */
void sle_client_sle_enable_cbk(errcode_t status);
void sle_announce_enable_cbk(uint32_t announce_id, errcode_t status);
void sle_announce_disable_cbk(uint32_t announce_id, errcode_t status);
void sle_announce_terminal_cbk(uint32_t announce_id);

/* ---- 连接管理回调 ---- */
void sle_connect_state_changed_cbk(uint16_t conn_id, const sle_addr_t *addr, sle_acb_state_t conn_state,
                                   sle_pair_state_t pair_state, sle_disc_reason_t disc_reason);
void sle_pair_complete_cbk(uint16_t conn_id, const sle_addr_t *addr, errcode_t status);

/* ---- SSAPS 服务端回调 ---- */
void ssaps_mtu_changed_cbk(uint8_t server_id, uint16_t conn_id, ssap_exchange_info_t *mtu_size, errcode_t status);
void ssaps_start_service_cbk(uint8_t server_id, uint16_t handle, errcode_t status);
void ssaps_add_service_cbk(uint8_t server_id, sle_uuid_t *uuid, uint16_t handle, errcode_t status);
void ssaps_add_property_cbk(uint8_t server_id, sle_uuid_t *uuid, uint16_t service_handle, uint16_t handle,
                            errcode_t status);
void ssaps_add_descriptor_cbk(uint8_t server_id, sle_uuid_t *uuid, uint16_t service_handle, uint16_t property_handle,
                              errcode_t status);
void ssaps_delete_all_service_cbk(uint8_t server_id, errcode_t status);
void ssaps_read_request_cbk(uint8_t server_id, uint16_t conn_id, ssaps_req_read_cb_t *read_cb_para,
                            errcode_t status);
void ssaps_write_request_cbk(uint8_t server_id, uint16_t conn_id, ssaps_req_write_cb_t *write_cb_para,
                             errcode_t status);

/* ---- UUID 辅助 ---- */
void encode2byte_little(uint8_t *ptr, uint16_t data);
void sle_uuid_set_base(sle_uuid_t *out);
void sle_uuid_setu2(uint16_t u2, sle_uuid_t *out);
void sle_uuid_print(sle_uuid_t *uuid);

#endif
