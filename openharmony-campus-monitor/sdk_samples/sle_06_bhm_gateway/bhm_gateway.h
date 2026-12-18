#ifndef BHM_GATEWAY_H
#define BHM_GATEWAY_H

#include <stdint.h>
#include "bhm_protocol.h"

/* 网关本地设备名，节点侧扫描时按这个名字找网关 */
#define BHM_GATEWAY_NAME "BHM-GW"

/* 服务与特征 UUID，节点侧必须用同一组值 */
#define BHM_UUID_SERVER_SERVICE 0xABCD
#define BHM_UUID_SERVER_NTF_REPORT 0xBCDE

/* ============= 连接与广播参数 ============= */
/* SDK 未提供这些宏，各例程按需自定义，这里沿用官方数值 */
#define SLE_CONN_INTV_MIN_DEFAULT 0x32
#define SLE_CONN_INTV_MAX_DEFAULT 0x32
#define SLE_ADV_INTERVAL_MIN_DEFAULT 0xC8
#define SLE_ADV_INTERVAL_MAX_DEFAULT 0xC8
#define SLE_CONN_SUPERVISION_TIMEOUT_DEFAULT 0x1F4
#define SLE_CONN_MAX_LATENCY 0x1F3
#define SLE_ADV_TX_POWER 20
#define SLE_ADV_HANDLE_DEFAULT 1
#define SLE_ADV_DATA_LEN_MAX 251

#define OCTET_BIT_LEN 8
#define UUID_LEN_2 2
#define UUID_16BIT_LEN 2
#define UUID_128BIT_LEN 16

typedef struct sle_adv_common_value {
    uint8_t type;
    uint8_t length;
    uint8_t value;
} sle_adv_common_value_t;

typedef enum sle_adv_channel {
    SLE_ADV_CHANNEL_MAP_77 = 0x01,
    SLE_ADV_CHANNEL_MAP_78 = 0x02,
    SLE_ADV_CHANNEL_MAP_79 = 0x04,
    SLE_ADV_CHANNEL_MAP_DEFAULT = 0x07
} sle_adv_channel_map_t;

typedef enum sle_adv_data {
    SLE_ADV_DATA_TYPE_DISCOVERY_LEVEL = 0x01,
    SLE_ADV_DATA_TYPE_ACCESS_MODE = 0x02,
    SLE_ADV_DATA_TYPE_SERVICE_DATA_16BIT_UUID = 0x03,
    SLE_ADV_DATA_TYPE_SERVICE_DATA_128BIT_UUID = 0x04,
    SLE_ADV_DATA_TYPE_COMPLETE_LIST_OF_16BIT_SERVICE_UUIDS = 0x05,
    SLE_ADV_DATA_TYPE_COMPLETE_LIST_OF_128BIT_SERVICE_UUIDS = 0x06,
    SLE_ADV_DATA_TYPE_INCOMPLETE_LIST_OF_16BIT_SERVICE_UUIDS = 0x07,
    SLE_ADV_DATA_TYPE_INCOMPLETE_LIST_OF_128BIT_SERVICE_UUIDS = 0x08,
    SLE_ADV_DATA_TYPE_SERVICE_STRUCTURE_HASH_VALUE = 0x09,
    SLE_ADV_DATA_TYPE_SHORTENED_LOCAL_NAME = 0x0A,
    SLE_ADV_DATA_TYPE_COMPLETE_LOCAL_NAME = 0x0B,
    SLE_ADV_DATA_TYPE_TX_POWER_LEVEL = 0x0C,
    SLE_ADV_DATA_TYPE_SLB_COMMUNICATION_DOMAIN = 0x0D,
    SLE_ADV_DATA_TYPE_SLB_MEDIA_ACCESS_LAYER_ID = 0x0E,
    SLE_ADV_DATA_TYPE_EXTENDED = 0xFE,
    SLE_ADV_DATA_TYPE_MANUFACTURER_SPECIFIC_DATA = 0xFF
} sle_adv_data_type_t;

/*
 * 收到一帧完整报文后的业务入口。节点侧所有数据最终都汇到这里，
 * 上云、本地台账、声光告警都从这个函数往外延伸。
 */
void bhm_gateway_on_frame(int slot, const bhm_frame_t *frame);

/* 单播 / 广播下发。返回 ERRCODE_SUCC 或第一个失败节点的错误码 */
int bhm_gateway_send_node(uint8_t node_id, uint8_t type, const uint8_t *payload, uint8_t payload_len);
int bhm_gateway_broadcast(uint8_t type, const uint8_t *payload, uint8_t payload_len);

#endif
