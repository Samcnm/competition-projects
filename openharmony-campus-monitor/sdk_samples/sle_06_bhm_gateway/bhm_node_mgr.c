#include "bhm_node_mgr.h"
#include "common_def.h"
#include "soc_osal.h"
#include "securec.h"

static bhm_node_t g_nodes[BHM_MAX_NODES];
static osal_mutex g_nodes_lock;
static unsigned long long g_offline_timeout;
static bhm_node_offline_cb_t g_offline_cb;
static uint8_t g_inited;

/*
 * 曾经注册过的 node_id 和当时的硬件形态，按 node_id 索引（1..BHM_MAX_NODES）。
 *
 * 为什么槽位表之外还要单独记一份：节点被拔电时，SLE 链路先断，
 * bhm_node_unlink 当场把槽位 memset 掉，根本等不到 15s 的遥测超时。
 * 没有这份记忆，网关会把"拔掉的节点"当成"从没来过"（IDLE），
 * 屏上不判 L3、蜂鸣器不响、云端也收不到 NODE_OFF —— 而"拔掉一个节点"
 * 恰恰是现场和答辩最常用来演示掉线告警的动作。
 */
static uint8_t g_seen[BHM_MAX_NODES + 1];
static uint8_t g_seen_hw[BHM_MAX_NODES + 1];

static void bhm_node_lock(void)
{
    if (osal_mutex_lock(&g_nodes_lock) != OSAL_SUCCESS) {
        printf("[%s] lock failed\n", __FUNCTION__);
    }
}

static void bhm_node_unlock(void)
{
    osal_mutex_unlock(&g_nodes_lock);
}

int bhm_node_mgr_init(void)
{
    if (g_inited) {
        return 0;
    }
    if (memset_s(g_nodes, sizeof(g_nodes), 0, sizeof(g_nodes)) != EOK) {
        return -1;
    }
    if (memset_s(g_seen, sizeof(g_seen), 0, sizeof(g_seen)) != EOK) {
        return -1;
    }
    if (memset_s(g_seen_hw, sizeof(g_seen_hw), 0, sizeof(g_seen_hw)) != EOK) {
        return -1;
    }
    if (osal_mutex_init(&g_nodes_lock) != OSAL_SUCCESS) {
        printf("[%s] mutex init failed\n", __FUNCTION__);
        return -1;
    }
    g_offline_timeout = osal_msecs_to_jiffies(BHM_NODE_OFFLINE_TIMEOUT_MS);
    g_inited = 1;
    return 0;
}

int bhm_node_link(uint16_t conn_id, const uint8_t *addr)
{
    if (!g_inited || conn_id == BHM_CONN_ID_INVALID) {
        return -1;
    }

    int slot = -1;
    bhm_node_lock();
    for (int i = 0; i < BHM_MAX_NODES; i++) {
        if (g_nodes[i].used && g_nodes[i].conn_id == conn_id) {
            slot = i; /* 重复上报同一 conn_id，按刷新处理 */
            break;
        }
        if (!g_nodes[i].used && slot < 0) {
            slot = i;
        }
    }
    if (slot >= 0) {
        bhm_node_t *node = &g_nodes[slot];
        /* 整个槽位清干净再填，避免上一次连接的残留统计被误当成这一个节点的 */
        if (memset_s(node, sizeof(bhm_node_t), 0, sizeof(bhm_node_t)) != EOK) {
            slot = -1;
        } else {
            node->used = 1;
            node->conn_id = conn_id;
            node->state = BHM_NODE_LINKED;
            node->last_rx = osal_get_jiffies();
            if (addr != NULL) {
                (void)memcpy_s(node->addr, sizeof(node->addr), addr, sizeof(node->addr));
            }
        }
    }
    bhm_node_unlock();

    if (slot < 0) {
        printf("[%s] no free slot, conn_id:%x\n", __FUNCTION__, conn_id);
    }
    return slot;
}

void bhm_node_unlink(uint16_t conn_id)
{
    if (!g_inited) {
        return;
    }
    uint8_t gone_id = 0;
    uint8_t was_online = 0;
    bhm_node_lock();
    for (int i = 0; i < BHM_MAX_NODES; i++) {
        if (g_nodes[i].used && g_nodes[i].conn_id == conn_id) {
            printf("[%s] slot:%d node_id:%d conn_id:%x\n", __FUNCTION__, i, g_nodes[i].node_id, conn_id);
            gone_id = g_nodes[i].node_id;
            was_online = (g_nodes[i].state == BHM_NODE_ONLINE) ? 1 : 0;
            (void)memset_s(&g_nodes[i], sizeof(bhm_node_t), 0, sizeof(bhm_node_t));
            break;
        }
    }
    bhm_node_unlock();

    /*
     * 链路断开 = 最典型的节点掉线（拔电、走远、板子复位）。槽位已经清了，
     * poll_timeout 那条"ONLINE 超时"的路不会走到这里，所以在这里补一次回调，
     * 云端才能收到 NODE_OFF，本地屏也能立刻按 L3 处理。
     * was_online 过滤掉"连上了但从没注册成功"的情况——那不是掉线，是没上线。
     */
    if (was_online != 0 && gone_id != 0 && g_offline_cb != NULL) {
        g_offline_cb(gone_id);
    }
}

int bhm_node_find_conn(uint16_t conn_id)
{
    int slot = -1;
    if (!g_inited) {
        return -1;
    }
    bhm_node_lock();
    for (int i = 0; i < BHM_MAX_NODES; i++) {
        if (g_nodes[i].used && g_nodes[i].conn_id == conn_id) {
            slot = i;
            break;
        }
    }
    bhm_node_unlock();
    return slot;
}

int bhm_node_find_id(uint8_t node_id)
{
    int slot = -1;
    if (!g_inited || node_id == 0) {
        return -1;
    }
    bhm_node_lock();
    for (int i = 0; i < BHM_MAX_NODES; i++) {
        if (g_nodes[i].used && g_nodes[i].node_id == node_id) {
            slot = i;
            break;
        }
    }
    bhm_node_unlock();
    return slot;
}

int bhm_node_register(int idx, uint8_t node_id, uint8_t hw_type, uint8_t fw_ver)
{
    if (!g_inited || idx < 0 || idx >= BHM_MAX_NODES || node_id == 0) {
        return -1;
    }

    int ret = 0;
    bhm_node_lock();
    if (!g_nodes[idx].used) {
        ret = -1;
    } else {
        /* node_id 必须全网唯一，否则上行业务路由会串 */
        for (int i = 0; i < BHM_MAX_NODES; i++) {
            if (i != idx && g_nodes[i].used && g_nodes[i].node_id == node_id) {
                printf("[%s] node_id:%d already on slot:%d\n", __FUNCTION__, node_id, i);
                ret = -1;
                break;
            }
        }
        if (ret == 0) {
            g_nodes[idx].node_id = node_id;
            g_nodes[idx].hw_type = hw_type;
            g_nodes[idx].fw_ver = fw_ver;
            g_nodes[idx].state = BHM_NODE_ONLINE;
            g_nodes[idx].last_rx = osal_get_jiffies();
            /* 记住这个身份，拔电之后 bhm_node_info_of 还能按离线报出来 */
            g_seen[node_id] = 1;
            g_seen_hw[node_id] = hw_type;
        }
    }
    bhm_node_unlock();
    return ret;
}

void bhm_node_on_rx(int idx, uint16_t bytes)
{
    if (!g_inited || idx < 0 || idx >= BHM_MAX_NODES) {
        return;
    }
    bhm_node_lock();
    if (g_nodes[idx].used) {
        g_nodes[idx].rx_bytes += bytes;
        g_nodes[idx].last_rx = osal_get_jiffies();
        /* 只要还在上报就从离线恢复，不需要重新注册 */
        if (g_nodes[idx].state == BHM_NODE_OFFLINE) {
            g_nodes[idx].state = BHM_NODE_ONLINE;
        }
    }
    bhm_node_unlock();
}

void bhm_node_on_tx(int idx)
{
    if (!g_inited || idx < 0 || idx >= BHM_MAX_NODES) {
        return;
    }
    bhm_node_lock();
    if (g_nodes[idx].used) {
        g_nodes[idx].tx_frames++;
    }
    bhm_node_unlock();
}

void bhm_node_count_frame(int idx)
{
    if (!g_inited || idx < 0 || idx >= BHM_MAX_NODES) {
        return;
    }
    bhm_node_lock();
    if (g_nodes[idx].used) {
        g_nodes[idx].rx_frames++;
        g_nodes[idx].last_rx = osal_get_jiffies();
        if (g_nodes[idx].state == BHM_NODE_OFFLINE) {
            g_nodes[idx].state = BHM_NODE_ONLINE;
        }
    }
    bhm_node_unlock();
}

void bhm_node_count_drop(int idx)
{
    if (!g_inited || idx < 0 || idx >= BHM_MAX_NODES) {
        return;
    }
    bhm_node_lock();
    if (g_nodes[idx].used) {
        g_nodes[idx].resync++;
    }
    bhm_node_unlock();
}

void bhm_node_count_crc(int idx)
{
    if (!g_inited || idx < 0 || idx >= BHM_MAX_NODES) {
        return;
    }
    bhm_node_lock();
    if (g_nodes[idx].used) {
        g_nodes[idx].crc_err++;
    }
    bhm_node_unlock();
}

void bhm_node_feed(int idx, const uint8_t *data, uint16_t len, bhm_frame_cb_t on_frame)
{
    if (!g_inited || idx < 0 || idx >= BHM_MAX_NODES || data == NULL || on_frame == NULL) {
        return;
    }

    for (uint16_t i = 0; i < len; i++) {
        bhm_frame_t frame;
        int ret = bhm_parser_feed(&g_nodes[idx].parser, data[i], &frame);
        if (ret < 0) {
            /* CRC 失败与失步是两类不同的链路问题，混在一起统计会看不出原因 */
            if (ret == BHM_PARSER_ERR_CRC) {
                bhm_node_count_crc(idx);
            } else {
                bhm_node_count_drop(idx);
            }
            continue;
        }
        if (ret == 0) {
            continue;
        }
        bhm_node_count_frame(idx);
        on_frame(idx, &frame);
    }

    bhm_node_on_rx(idx, len);
}

int bhm_node_poll_timeout(void)
{
    int newly_offline = 0;
    if (!g_inited) {
        return 0;
    }

    uint8_t off_ids[BHM_MAX_NODES];
    unsigned long long now = osal_get_jiffies();
    bhm_node_lock();
    for (int i = 0; i < BHM_MAX_NODES; i++) {
        bhm_node_t *node = &g_nodes[i];
        if (!node->used || node->state != BHM_NODE_ONLINE) {
            continue;
        }
        /* 无符号相减，jiffies 回卷也能正确比较 */
        if ((now - node->last_rx) > g_offline_timeout) {
            node->state = BHM_NODE_OFFLINE;
            off_ids[newly_offline++] = node->node_id;
            printf("[%s] slot:%d node_id:%d offline\n", __FUNCTION__, i, node->node_id);
        }
    }
    bhm_node_unlock();

    /* 放锁之后才回调：掉线要发 MQTT 上云，持锁干这事会把整张节点表锁住 */
    for (int i = 0; i < newly_offline; i++) {
        if (g_offline_cb != NULL) {
            g_offline_cb(off_ids[i]);
        }
    }
    return newly_offline;
}

void bhm_node_set_offline_cb(bhm_node_offline_cb_t cb)
{
    g_offline_cb = cb;
}

int bhm_node_online_count(void)
{
    int count = 0;
    if (!g_inited) {
        return 0;
    }
    bhm_node_lock();
    for (int i = 0; i < BHM_MAX_NODES; i++) {
        if (g_nodes[i].used && g_nodes[i].state == BHM_NODE_ONLINE) {
            count++;
        }
    }
    bhm_node_unlock();
    return count;
}

int bhm_node_linked_count(void)
{
    int count = 0;
    if (!g_inited) {
        return 0;
    }
    bhm_node_lock();
    for (int i = 0; i < BHM_MAX_NODES; i++) {
        if (g_nodes[i].used) {
            count++;
        }
    }
    bhm_node_unlock();
    return count;
}

uint16_t bhm_node_conn_id_at(int idx)
{
    uint16_t conn_id = BHM_CONN_ID_INVALID;
    if (!g_inited || idx < 0 || idx >= BHM_MAX_NODES) {
        return conn_id;
    }
    bhm_node_lock();
    if (g_nodes[idx].used) {
        conn_id = g_nodes[idx].conn_id;
    }
    bhm_node_unlock();
    return conn_id;
}

uint16_t bhm_node_conn_id_of(uint8_t node_id)
{
    uint16_t conn_id = BHM_CONN_ID_INVALID;
    if (!g_inited) {
        return conn_id;
    }
    bhm_node_lock();
    for (int i = 0; i < BHM_MAX_NODES; i++) {
        if (g_nodes[i].used && g_nodes[i].node_id == node_id) {
            conn_id = g_nodes[i].conn_id;
            break;
        }
    }
    bhm_node_unlock();
    return conn_id;
}

uint8_t bhm_node_hw_type_at(int idx)
{
    uint8_t hw_type = 0;
    if (!g_inited || idx < 0 || idx >= BHM_MAX_NODES) {
        return hw_type;
    }
    bhm_node_lock();
    if (g_nodes[idx].used) {
        hw_type = g_nodes[idx].hw_type;
    }
    bhm_node_unlock();
    return hw_type;
}

/*
 * 按 node_id 一次性取到连接状态和硬件形态，给网关 OLED 用。
 * 为什么要按 node_id 而不是按槽位：屏幕上的行要稳定，节点重连会换槽位，
 * 按槽位显示会让"节点2"那一行突然跑去第一行。node_id 是烧固件时定死的，不变。
 * 一次调用拿两个字段也是为了少加一次锁——OLED 刷新在 200ms 主循环里，
 * 每个节点单独查一次就是 8 次加锁。
 */
int bhm_node_info_of(uint8_t node_id, uint8_t *state, uint8_t *hw_type)
{
    if (state != NULL) {
        *state = BHM_NODE_IDLE;
    }
    if (hw_type != NULL) {
        *hw_type = 0;
    }
    if (!g_inited || node_id == 0) {
        return -1;
    }

    int ret = -1;
    bhm_node_lock();
    for (int i = 0; i < BHM_MAX_NODES; i++) {
        if (!g_nodes[i].used || g_nodes[i].node_id != node_id) {
            continue;
        }
        if (state != NULL) {
            *state = g_nodes[i].state;
        }
        if (hw_type != NULL) {
            *hw_type = g_nodes[i].hw_type;
        }
        ret = i;
        break;
    }
    /*
     * 表里没有、但历史上注册过 —— 说明它的链路已经断了（拔电/走远/复位）。
     * 按离线报出去，bhm_gw_ui_pick 才会判 L3，蜂鸣器和灯才响，云端才会有
     * NODE_OFF。从没注册过的 node_id 仍然是 IDLE：网关一上电不能冲所有人报 L3。
     */
    if (ret < 0 && node_id <= BHM_MAX_NODES && g_seen[node_id] != 0) {
        if (state != NULL) {
            *state = BHM_NODE_OFFLINE;
        }
        if (hw_type != NULL) {
            *hw_type = g_seen_hw[node_id];
        }
    }
    bhm_node_unlock();
    return ret;
}

void bhm_node_dump(void)
{
    static const char *state_name[] = {"idle", "linked", "online", "offline"};

    if (!g_inited) {
        return;
    }
    printf("[bhm] node table online:%d linked:%d\n", bhm_node_online_count(), bhm_node_linked_count());
    bhm_node_lock();
    for (int i = 0; i < BHM_MAX_NODES; i++) {
        bhm_node_t *node = &g_nodes[i];
        if (!node->used) {
            continue;
        }
        printf("[bhm] slot:%d id:%d hw:%02x fw:%02x conn:%04x state:%s addr:%02x:**:**:**:%02x:%02x "
               "rx:%u/%uB tx:%u crc_err:%u resync:%u\n",
               i, node->node_id, node->hw_type, node->fw_ver, node->conn_id,
               state_name[node->state], node->addr[0], node->addr[4], node->addr[5],
               node->rx_frames, node->rx_bytes, node->tx_frames, node->crc_err, node->resync);
    }
    bhm_node_unlock();
}
