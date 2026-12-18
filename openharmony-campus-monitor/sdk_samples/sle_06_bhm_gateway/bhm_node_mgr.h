#ifndef BHM_NODE_MGR_H
#define BHM_NODE_MGR_H

#include <stdint.h>
#include "bhm_protocol.h"

/*
 * 网关侧多节点连接表。
 *
 * WS63 作为星闪 SLE 服务端时，协议栈给每个接入节点分配独立 conn_id，
 * 而官方 sle_01 / sle_05 例程只用一个全局 g_sle_conn_hdl，第二个节点接入会把
 * 第一个覆盖掉。本模块以 conn_id 为 key 管理多路连接，并提供 node_id 注册、
 * 收发统计与超时离线判定，是网关多节点的基础。
 */

#define BHM_MAX_NODES 8

/* 超过该时间没收到节点任何报文即判离线 */
#define BHM_NODE_OFFLINE_TIMEOUT_MS 15000

/* 未连接 / 查找失败时返回的 conn_id */
#define BHM_CONN_ID_INVALID 0xFFFF

typedef enum {
    BHM_NODE_IDLE = 0, /* 空槽 */
    BHM_NODE_LINKED,   /* SLE 已连接，尚未收到注册帧，身份未知 */
    BHM_NODE_ONLINE,   /* 已注册，且在超时时间内持续有上报 */
    BHM_NODE_OFFLINE,  /* 曾经上线，超过超时时间没有上报 */
} bhm_node_state_t;

typedef struct {
    uint8_t  used;
    uint16_t conn_id;
    uint8_t  addr[6];
    uint8_t  node_id; /* 0 表示尚未注册 */
    uint8_t  hw_type;
    uint8_t  fw_ver;
    uint8_t  state; /* bhm_node_state_t */
    unsigned long long last_rx;
    uint32_t rx_frames;
    uint32_t rx_bytes;
    uint32_t tx_frames;
    uint32_t crc_err;
    uint32_t resync;
    bhm_parser_t parser; /* 每个连接独立的流式解析器，跨 write 分包可拼回 */
} bhm_node_t;

/* 建表并创建内部互斥锁，app_run 入口最早调用，失败返回非 0 */
int bhm_node_mgr_init(void);

/* SLE 连接建立：占一个空槽并记下 conn_id 与对端地址，返回槽位号，满了返回 -1 */
int bhm_node_link(uint16_t conn_id, const uint8_t *addr);

/* SLE 连接断开：按 conn_id 摘除对应槽位 */
void bhm_node_unlink(uint16_t conn_id);

int bhm_node_find_conn(uint16_t conn_id);
int bhm_node_find_id(uint8_t node_id);

/* 收到注册帧后登记节点身份，node_id 已被别的槽占用返回 -1 */
int bhm_node_register(int idx, uint8_t node_id, uint8_t hw_type, uint8_t fw_ver);

void bhm_node_on_rx(int idx, uint16_t bytes);
void bhm_node_count_frame(int idx);
void bhm_node_count_drop(int idx);
void bhm_node_count_crc(int idx);
void bhm_node_on_tx(int idx);

/*
 * 把一段收到的字节喂给指定槽位的解析器，每解出一帧就回调 on_frame。
 * 解析过程不持锁：on_frame 内部会再调用本模块的接口，持锁进来会自成死锁。
 * 代价是极端情况下（解析途中该槽被摘除又重新分配）统计可能记到新节点头上，
 * 对监测场景可接受。
 */
typedef void (*bhm_frame_cb_t)(int slot, const bhm_frame_t *frame);
void bhm_node_feed(int idx, const uint8_t *data, uint16_t len, bhm_frame_cb_t on_frame);

/* 主循环周期调用，把超时未上报的在线节点改判离线，返回本次新判离线的数量 */
int bhm_node_poll_timeout(void);

/*
 * 判离线时的回调。poll_timeout 持锁收集、放锁后才调用，
 * 所以回调里可以安全地再调本模块的接口（不会再拿锁），也可以做发 MQTT 这类慢动作。
 * node_id 为 0 表示该槽还没注册过、身份未知。
 */
typedef void (*bhm_node_offline_cb_t)(uint8_t node_id);
void bhm_node_set_offline_cb(bhm_node_offline_cb_t cb);

int bhm_node_online_count(void);
int bhm_node_linked_count(void);

/*
 * 按 node_id 取连接状态与硬件形态。state/hw_type 可为 NULL。
 * 表里没这个人返回 -1，此时 *state 已被置成 BHM_NODE_IDLE、*hw_type 置 0，
 * 调用方不用先判断返回值再决定要不要读输出。
 * 返回 >= 0 时是槽位号（目前没有调用方需要，返回它只是为了以后好扩展）。
 */
int bhm_node_info_of(uint8_t node_id, uint8_t *state, uint8_t *hw_type);

uint16_t bhm_node_conn_id_at(int idx);      /* 槽位未连接返回 BHM_CONN_ID_INVALID */
uint16_t bhm_node_conn_id_of(uint8_t node_id);
uint8_t  bhm_node_hw_type_at(int idx);      /* 未注册返回 0，调用方按"无阈值表"处理 */

void bhm_node_dump(void);

#endif
