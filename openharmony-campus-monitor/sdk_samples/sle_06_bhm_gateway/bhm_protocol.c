#include "bhm_protocol.h"
#include "securec.h"

/* CRC-8，多项式 0x07，初值 0x00，无反转无异或输出 */
uint8_t bhm_crc8(const uint8_t *data, uint16_t len)
{
    uint8_t crc = 0x00;
    for (uint16_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (uint8_t bit = 0; bit < 8; bit++) {
            crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x07) : (uint8_t)(crc << 1);
        }
    }
    return crc;
}

void bhm_parser_init(bhm_parser_t *parser)
{
    if (parser == NULL) {
        return;
    }
    if (memset_s(parser, sizeof(bhm_parser_t), 0, sizeof(bhm_parser_t)) != EOK) {
        return;
    }
}

int bhm_parser_feed(bhm_parser_t *parser, uint8_t byte, bhm_frame_t *out)
{
    if (parser == NULL || out == NULL) {
        return -1;
    }

    /* 未同步时只认 SOF，其余字节直接丢弃，避免把垃圾当帧头 */
    if (parser->len == 0 && byte != BHM_FRAME_SOF) {
        return 0;
    }

    /* 缓冲区满说明这一直没凑齐过整帧，丢弃重来（防御性分支，正常不会走到） */
    if (parser->len >= BHM_FRAME_MAX_LEN) {
        parser->len = 0;
        parser->resync++;
        if (byte != BHM_FRAME_SOF) {
            return BHM_PARSER_ERR_RESYNC;
        }
    }

    parser->buf[parser->len++] = byte;

    if (parser->len < BHM_FRAME_HDR_LEN) {
        return 0;
    }

    /* 长度字段到手，先挡掉非法长度，否则会一直收到缓冲区满 */
    uint8_t payload_len = parser->buf[BHM_OFF_LEN];
    if (payload_len > BHM_PAYLOAD_MAX) {
        parser->resync++;
        parser->len = 0;
        return BHM_PARSER_ERR_RESYNC;
    }

    uint16_t total = (uint16_t)(BHM_FRAME_HDR_LEN + payload_len + BHM_FRAME_TAIL_LEN);
    if (parser->len < total) {
        return 0;
    }

    if (parser->buf[0] != BHM_FRAME_SOF || parser->buf[BHM_OFF_VER] != BHM_FRAME_VER) {
        parser->resync++;
        parser->len = 0;
        return BHM_PARSER_ERR_RESYNC;
    }

    /* CRC 覆盖 VER 起到 PAYLOAD 结束，共 total - 2 字节 */
    if (bhm_crc8(&parser->buf[BHM_OFF_VER], (uint16_t)(total - 2)) != parser->buf[total - 1]) {
        parser->crc_err++;
        parser->len = 0;
        return BHM_PARSER_ERR_CRC;
    }

    out->node_id = parser->buf[BHM_OFF_NODE_ID];
    out->type = parser->buf[BHM_OFF_TYPE];
    out->len = payload_len;
    if (payload_len > 0) {
        if (memcpy_s(out->payload, BHM_PAYLOAD_MAX, &parser->buf[BHM_FRAME_HDR_LEN], payload_len) != EOK) {
            parser->len = 0;
            return -1;
        }
    }

    parser->len = 0;
    return 1;
}

int bhm_frame_pack(uint8_t *out, uint16_t out_size, uint8_t node_id, uint8_t type,
                   const uint8_t *payload, uint8_t payload_len)
{
    if (out == NULL || (payload == NULL && payload_len > 0)) {
        return -1;
    }
    if (payload_len > BHM_PAYLOAD_MAX) {
        return -1;
    }

    uint16_t total = (uint16_t)(BHM_FRAME_HDR_LEN + payload_len + BHM_FRAME_TAIL_LEN);
    if (out_size < total) {
        return -1;
    }

    out[0] = BHM_FRAME_SOF;
    out[BHM_OFF_VER] = BHM_FRAME_VER;
    out[BHM_OFF_NODE_ID] = node_id;
    out[BHM_OFF_TYPE] = type;
    out[BHM_OFF_LEN] = payload_len;
    if (payload_len > 0) {
        if (memcpy_s(&out[BHM_FRAME_HDR_LEN], payload_len, payload, payload_len) != EOK) {
            return -1;
        }
    }

    out[total - 1] = bhm_crc8(&out[BHM_OFF_VER], (uint16_t)(total - 2));
    return (int)total;
}
