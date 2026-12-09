#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Xbox 360 (XInput) USB interface descriptor total length:
 *   9B Interface + 17B XInput vendor descriptor + 7B EP IN + 7B EP OUT = 40B
 */
#define ROVER_XINPUT_DESC_LEN 40U

/* Standard Xbox 360 XInput interface descriptor block (Class=0xFF, SubClass=0x5D, Protocol=0x01).
 * Automatically binds to Microsoft's built-in xusb22.sys driver on Windows 10/11 and xpad on Linux.
 */
#define ROVER_XINPUT_DESCRIPTOR(_itfnum, _stridx, _epin, _epout, _poll_ms) \
    /* Interface Descriptor (9 bytes) */ \
    9, TUSB_DESC_INTERFACE, (_itfnum), 0, 2, 0xFF, 0x5D, 0x01, (_stridx), \
    /* XInput Vendor-Specific Descriptor (17 bytes, type 0x21) */ \
    0x11, 0x21, 0x10, 0x01, 0x01, 0x25, (_epin), 0x14, \
    0x03, 0x03, 0x03, 0x04, 0x13, (_epout), 0x08, 0x03, 0x03, \
    /* Interrupt IN Endpoint (7 bytes, 32-byte packet) */ \
    7, TUSB_DESC_ENDPOINT, (_epin), TUSB_XFER_INTERRUPT, U16_TO_U8S_LE(32), (_poll_ms), \
    /* Interrupt OUT Endpoint (7 bytes, 32-byte packet, LED/rumble from host) */ \
    7, TUSB_DESC_ENDPOINT, (_epout), TUSB_XFER_INTERRUPT, U16_TO_U8S_LE(32), 8

/* Standard XInput button bitmasks (matches XINPUT_GAMEPAD_*). */
#define ROVER_XBOX_DPAD_UP        0x0001U
#define ROVER_XBOX_DPAD_DOWN      0x0002U
#define ROVER_XBOX_DPAD_LEFT      0x0004U
#define ROVER_XBOX_DPAD_RIGHT     0x0008U
#define ROVER_XBOX_START          0x0010U
#define ROVER_XBOX_BACK           0x0020U
#define ROVER_XBOX_LEFT_THUMB     0x0040U
#define ROVER_XBOX_RIGHT_THUMB    0x0080U
#define ROVER_XBOX_LEFT_SHOULDER  0x0100U
#define ROVER_XBOX_RIGHT_SHOULDER 0x0200U
#define ROVER_XBOX_GUIDE          0x0400U
#define ROVER_XBOX_A              0x1000U
#define ROVER_XBOX_B              0x2000U
#define ROVER_XBOX_X              0x4000U
#define ROVER_XBOX_Y              0x8000U

/* Returns true when the XInput USB interface is mounted and its IN endpoint is idle. */
bool rover_xinput_ready(void);

/* Send a 20-byte Xbox 360 XInput gamepad report. */
bool rover_xinput_send_report(
    uint16_t buttons,
    uint8_t lt,
    uint8_t rt,
    int16_t lx,
    int16_t ly,
    int16_t rx,
    int16_t ry
);

/* Reset all Xbox 360 buttons, triggers, and analog sticks to neutral. */
bool rover_xinput_release_all(void);

/* Returns true when any Xbox button, trigger, or stick is non-zero (for safety watchdog). */
bool rover_xinput_has_active_inputs(void);

/* Read latest host-sent rumble motor intensities (0..255). */
void rover_xinput_get_rumble(uint8_t *left_motor, uint8_t *right_motor);

#ifdef __cplusplus
}
#endif
