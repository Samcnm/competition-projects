#ifndef BHM_NODE_CALLBACKS_H
#define BHM_NODE_CALLBACKS_H

#include <stdint.h>
#include "errcode.h"
#include "sle_common.h"
#include "sle_connection_manager.h"
#include "sle_ssap_client.h"
#include "sle_device_discovery.h"

/* ============= 设备公开 / 扫描 ============= */
void sle_client_sle_enable_cbk(errcode_t status);
void sle_client_seek_enable_cbk(errcode_t status);
void sle_client_seek_result_info_cbk(sle_seek_result_info_t *seek_result_data);
void sle_client_seek_disable_cbk(errcode_t status);

/* ============= 连接管理 ============= */
void sle_client_connect_state_changed_cbk(uint16_t conn_id, const sle_addr_t *addr, sle_acb_state_t conn_state,
                                          sle_pair_state_t pair_state, sle_disc_reason_t disc_reason);
void sle_sample_pair_complete_cbk(uint16_t conn_id, const sle_addr_t *addr, errcode_t status);
void sle_sample_update_req_cb(uint16_t conn_id, errcode_t status, const sle_connection_param_update_req_t *param);
void sle_sample_update_cb(uint16_t conn_id, errcode_t status, const sle_connection_param_update_evt_t *param);
void sle_sample_read_rssi_cb(uint16_t conn_id, int8_t rssi, errcode_t status);

/* ============= SSAP 客户端 ============= */
void sle_client_exchange_info_cb(uint8_t client_id, uint16_t conn_id, ssap_exchange_info_t *param, errcode_t status);
void sle_client_find_structure_cb(uint8_t client_id, uint16_t conn_id, ssapc_find_service_result_t *service,
                                  errcode_t status);
void sle_client_find_structure_cmp_cb(uint8_t client_id, uint16_t conn_id,
                                      ssapc_find_structure_result_t *structure_result, errcode_t status);
void sle_client_find_property_cb(uint8_t client_id, uint16_t conn_id, ssapc_find_property_result_t *property,
                                 errcode_t status);
void sle_client_write_cfm_cb(uint8_t client_id, uint16_t conn_id, ssapc_write_result_t *write_result,
                             errcode_t status);
void sle_client_read_cfm_cb(uint8_t client_id, uint16_t conn_id, ssapc_handle_value_t *read_data, errcode_t status);

/* 网关下行：通知与指示 */
void sle_notification_cb(uint8_t client_id, uint16_t conn_id, ssapc_handle_value_t *data, errcode_t status);
void sle_indication_cb(uint8_t client_id, uint16_t conn_id, ssapc_handle_value_t *data, errcode_t status);

#endif
