#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "rover_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ROVER_HID_REPORT_ID_KEYBOARD  1U
#define ROVER_HID_REPORT_ID_MOUSE     2U

/* Initialize TinyUSB composite HID (+ optional USB CDC interface via Kconfig). */
esp_err_t rover_usb_hid_init(void);

/* Returns true when USB is mounted by host and HID endpoint is available. */
bool rover_usb_hid_is_mounted(void);

/* Send a full 6-key-rollover keyboard state report. */
bool rover_usb_hid_send_keyboard(uint8_t modifiers, const uint8_t keys[ROVER_MAX_KEYS]);

/* Send a 16-bit relative mouse + scroll wheel report. */
bool rover_usb_hid_send_mouse(uint8_t buttons, int16_t dx, int16_t dy, int8_t wheel);

/* Atomically execute one decoded RoverInput command frame; returns rover_status_t. */
uint8_t rover_usb_hid_apply_frame(const rover_frame_t *frame);

/* Release every held keyboard key and mouse button immediately (safe for watchdog). */
void rover_usb_hid_release_all(void);

/* Timestamp (ms since boot) of the most recent valid input activity (for watchdog). */
int64_t rover_usb_hid_last_activity_ms(void);

/* Returns true if any keyboard key or mouse button is currently held down. */
bool rover_usb_hid_has_active_inputs(void);

#ifdef __cplusplus
}
#endif
