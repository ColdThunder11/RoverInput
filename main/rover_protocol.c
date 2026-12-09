#include "rover_protocol.h"

#include <string.h>

uint8_t rover_crc8(const uint8_t *data, size_t len)
{
    uint8_t crc = 0x00U;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) {
            if (crc & 0x80U) {
                crc = (uint8_t)((crc << 1) ^ 0x07U);
            } else {
                crc = (uint8_t)(crc << 1);
            }
        }
    }
    return crc;
}

void rover_parser_init(rover_parser_t *parser)
{
    memset(parser, 0, sizeof(*parser));
}

static void rover_resync(rover_parser_t *parser)
{
    /* Slide buffer to the next occurrence of ROVER_MAGIC_0 to recover from misaligned streams. */
    for (size_t i = 1; i < parser->len; ++i) {
        if (parser->buf[i] == ROVER_MAGIC_0) {
            size_t remaining = parser->len - i;
            memmove(parser->buf, parser->buf + i, remaining);
            parser->len = remaining;
            if (parser->len >= 2 && parser->buf[1] != ROVER_MAGIC_1) {
                rover_resync(parser);
            }
            return;
        }
    }
    parser->len = 0;
}

static void rover_decode_frame(const uint8_t raw[ROVER_FRAME_SIZE], rover_frame_t *out)
{
    memset(out, 0, sizeof(*out));
    out->cmd = raw[2];
    out->seq = raw[3];
    if (out->cmd == ROVER_CMD_GAMEPAD) {
        out->gp_buttons = (uint16_t)((uint16_t)raw[4] | ((uint16_t)raw[5] << 8));
        out->gp_lt      = raw[6];
        out->gp_rt      = raw[7];
        out->gp_lx      = (int16_t)((uint16_t)raw[8]  | ((uint16_t)raw[9]  << 8));
        out->gp_ly      = (int16_t)((uint16_t)raw[10] | ((uint16_t)raw[11] << 8));
        out->gp_rx      = (int16_t)((uint16_t)raw[12] | ((uint16_t)raw[13] << 8));
        out->gp_ry      = (int16_t)((uint16_t)raw[14] | ((uint16_t)raw[15] << 8));
        return;
    }
    out->modifiers = raw[4];
    memcpy(out->keys, &raw[5], ROVER_MAX_KEYS);
    out->buttons = raw[11];
    out->dx = (int16_t)((uint16_t)raw[12] | ((uint16_t)raw[13] << 8));
    out->dy = (int16_t)((uint16_t)raw[14] | ((uint16_t)raw[15] << 8));
    out->wheel = (int8_t)raw[16];
}

void rover_parser_feed(
    rover_parser_t *parser,
    const uint8_t *data,
    size_t len,
    rover_frame_handler_t handler,
    void *user_ctx
)
{
    for (size_t i = 0; i < len; ++i) {
        uint8_t byte = data[i];
        if (parser->len == 0) {
            if (byte != ROVER_MAGIC_0) {
                continue;
            }
            parser->buf[parser->len++] = byte;
            continue;
        }
        if (parser->len == 1) {
            if (byte == ROVER_MAGIC_1) {
                parser->buf[parser->len++] = byte;
            } else if (byte == ROVER_MAGIC_0) {
                parser->buf[0] = ROVER_MAGIC_0;
            } else {
                parser->len = 0;
            }
            continue;
        }

        parser->buf[parser->len++] = byte;
        if (parser->len < ROVER_FRAME_SIZE) {
            continue;
        }

        uint8_t expected_crc = rover_crc8(parser->buf, ROVER_FRAME_SIZE - 1U);
        if (expected_crc == parser->buf[ROVER_FRAME_SIZE - 1U]) {
            rover_frame_t frame;
            rover_decode_frame(parser->buf, &frame);
            parser->len = 0;
            parser->valid_frames++;
            if (handler != NULL) {
                handler(&frame, user_ctx);
            }
        } else {
            parser->crc_errors++;
            rover_resync(parser);
        }
    }
}

void rover_build_ack(uint8_t out[ROVER_ACK_SIZE], uint8_t cmd, uint8_t seq, uint8_t status)
{
    out[0] = ROVER_ACK_MAGIC_0;
    out[1] = ROVER_ACK_MAGIC_1;
    out[2] = cmd;
    out[3] = seq;
    out[4] = status;
    out[5] = rover_crc8(out, ROVER_ACK_SIZE - 1U);
}
