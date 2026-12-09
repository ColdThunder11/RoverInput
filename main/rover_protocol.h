#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ROVER_MAGIC_0      0x52U /* 'R' */
#define ROVER_MAGIC_1      0x56U /* 'V' */
#define ROVER_ACK_MAGIC_0  0x52U /* 'R' */
#define ROVER_ACK_MAGIC_1  0x41U /* 'A' */

#define ROVER_FRAME_SIZE   18U
#define ROVER_ACK_SIZE     6U
#define ROVER_MAX_KEYS     6U

typedef enum {
    ROVER_CMD_PING        = 0x01,
    ROVER_CMD_KEY_STATE   = 0x02,
    ROVER_CMD_MOUSE_REL   = 0x03,
    ROVER_CMD_SYNC_STATE  = 0x04,
    ROVER_CMD_RELEASE_ALL = 0x05,
    ROVER_CMD_GAMEPAD     = 0x06,
} rover_cmd_t;

typedef enum {
    ROVER_STATUS_OK            = 0x00,
    ROVER_STATUS_HID_NOT_READY = 0x01,
    ROVER_STATUS_UNKNOWN_CMD   = 0x02,
} rover_status_t;

typedef struct {
    uint8_t  cmd;
    uint8_t  seq;
    /* Keyboard + Mouse fields (CMD_KEY_STATE / CMD_MOUSE_REL / CMD_SYNC_STATE) */
    uint8_t  modifiers;
    uint8_t  keys[ROVER_MAX_KEYS];
    uint8_t  buttons;
    int16_t  dx;
    int16_t  dy;
    int8_t   wheel;
    /* Xbox 360 XInput Gamepad fields (CMD_GAMEPAD, mapped onto same 13B payload) */
    uint16_t gp_buttons;
    uint8_t  gp_lt;
    uint8_t  gp_rt;
    int16_t  gp_lx;
    int16_t  gp_ly;
    int16_t  gp_rx;
    int16_t  gp_ry;
} rover_frame_t;

typedef void (*rover_frame_handler_t)(const rover_frame_t *frame, void *user_ctx);

typedef struct {
    uint8_t buf[ROVER_FRAME_SIZE];
    size_t  len;
    uint32_t valid_frames;
    uint32_t crc_errors;
} rover_parser_t;

uint8_t rover_crc8(const uint8_t *data, size_t len);

void rover_parser_init(rover_parser_t *parser);

/* Feed an arbitrary byte chunk from USB CDC or TCP; invokes handler for every valid frame. */
void rover_parser_feed(
    rover_parser_t *parser,
    const uint8_t *data,
    size_t len,
    rover_frame_handler_t handler,
    void *user_ctx
);

void rover_build_ack(uint8_t out[ROVER_ACK_SIZE], uint8_t cmd, uint8_t seq, uint8_t status);

#ifdef __cplusplus
}
#endif
