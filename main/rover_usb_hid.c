#include "rover_usb_hid.h"

#include <string.h>

#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include "class/hid/hid_device.h"
#include "tinyusb.h"
#include "tusb.h"

#ifdef CONFIG_ROVER_USB_XBOX
#include "rover_usb_xinput.h"
#define ROVER_USB_BCD_USB    0x0210U /* USB 2.10 enables MS OS 2.0 BOS descriptor for XUSB10 */
#define ROVER_USB_BCD_DEVICE 0x0201U
#else
#define ROVER_USB_BCD_USB    0x0200U
#define ROVER_USB_BCD_DEVICE 0x0100U
#endif

#if CONFIG_ROVER_TRANSPORT_USB_CDC && !CONFIG_TINYUSB_CDC_ENABLED
#error "CONFIG_ROVER_TRANSPORT_USB_CDC requires CONFIG_TINYUSB_CDC_ENABLED=y (check sdkconfig)"
#endif

static const char *TAG = "rover_hid";

typedef struct __attribute__((packed)) {
    uint8_t buttons;
    int16_t x;
    int16_t y;
    int8_t  wheel;
} rover_hid_mouse_report_t;

/* Composite HID report descriptor:
 *   Report ID 1: Standard 6KRO keyboard (modifier + reserved + 6 usage codes)
 *   Report ID 2: 5-button, 16-bit relative X/Y (-32767..32767), 8-bit wheel mouse
 */
static const uint8_t s_hid_report_descriptor[] = {
    TUD_HID_REPORT_DESC_KEYBOARD(HID_REPORT_ID(ROVER_HID_REPORT_ID_KEYBOARD)),

    HID_USAGE_PAGE(HID_USAGE_PAGE_DESKTOP),
    HID_USAGE(HID_USAGE_DESKTOP_MOUSE),
    HID_COLLECTION(HID_COLLECTION_APPLICATION),
        HID_REPORT_ID(ROVER_HID_REPORT_ID_MOUSE)
        HID_USAGE(HID_USAGE_DESKTOP_POINTER),
        HID_COLLECTION(HID_COLLECTION_PHYSICAL),
            /* 5 mouse buttons (L, R, M, Back, Forward) + 3 padding bits */
            HID_USAGE_PAGE(HID_USAGE_PAGE_BUTTON),
            HID_USAGE_MIN(1),
            HID_USAGE_MAX(5),
            HID_LOGICAL_MIN(0),
            HID_LOGICAL_MAX(1),
            HID_REPORT_COUNT(5),
            HID_REPORT_SIZE(1),
            HID_INPUT(HID_DATA | HID_VARIABLE | HID_ABSOLUTE),
            HID_REPORT_COUNT(1),
            HID_REPORT_SIZE(3),
            HID_INPUT(HID_CONSTANT),

            /* 16-bit relative X and Y */
            HID_USAGE_PAGE(HID_USAGE_PAGE_DESKTOP),
            HID_USAGE(HID_USAGE_DESKTOP_X),
            HID_USAGE(HID_USAGE_DESKTOP_Y),
            HID_LOGICAL_MIN_N(-32767, 2),
            HID_LOGICAL_MAX_N(32767, 2),
            HID_REPORT_COUNT(2),
            HID_REPORT_SIZE(16),
            HID_INPUT(HID_DATA | HID_VARIABLE | HID_RELATIVE),

            /* 8-bit vertical scroll wheel */
            HID_USAGE(HID_USAGE_DESKTOP_WHEEL),
            HID_LOGICAL_MIN(0x81), /* -127 */
            HID_LOGICAL_MAX(0x7F), /* +127 */
            HID_REPORT_COUNT(1),
            HID_REPORT_SIZE(8),
            HID_INPUT(HID_DATA | HID_VARIABLE | HID_RELATIVE),
        HID_COLLECTION_END,
    HID_COLLECTION_END,
};

#ifdef CONFIG_ROVER_TRANSPORT_USB_CDC
enum {
    ITF_NUM_CDC = 0,
    ITF_NUM_CDC_DATA,
    ITF_NUM_HID,
#ifdef CONFIG_ROVER_USB_XBOX
    ITF_NUM_XINPUT,
#endif
    ITF_NUM_TOTAL
};

#define EPNUM_CDC_NOTIF   0x81
#define EPNUM_CDC_OUT     0x02
#define EPNUM_CDC_IN      0x82
#define EPNUM_HID         0x83
#ifdef CONFIG_ROVER_USB_XBOX
#define EPNUM_XINPUT_IN   0x84
#define EPNUM_XINPUT_OUT  0x04
#define TUSB_DESC_TOTAL_LEN (TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN + TUD_HID_DESC_LEN + ROVER_XINPUT_DESC_LEN)
#else
#define TUSB_DESC_TOTAL_LEN (TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN + TUD_HID_DESC_LEN)
#endif

static const tusb_desc_device_t s_device_descriptor = {
    .bLength            = sizeof(tusb_desc_device_t),
    .bDescriptorType    = TUSB_DESC_DEVICE,
    .bcdUSB             = ROVER_USB_BCD_USB,
    .bDeviceClass       = TUSB_CLASS_MISC,
    .bDeviceSubClass    = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol    = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0    = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor           = CONFIG_ROVER_USB_VID,
    .idProduct          = CONFIG_ROVER_USB_PID,
    .bcdDevice          = ROVER_USB_BCD_DEVICE,
    .iManufacturer      = 0x01,
    .iProduct           = 0x02,
    .iSerialNumber      = 0x03,
    .bNumConfigurations = 0x01,
};

static const uint8_t s_configuration_descriptor[] = {
    TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_TOTAL, 0, TUSB_DESC_TOTAL_LEN, TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP, 100),
    TUD_CDC_DESCRIPTOR(ITF_NUM_CDC, 4, EPNUM_CDC_NOTIF, 8, EPNUM_CDC_OUT, EPNUM_CDC_IN, 64),
    TUD_HID_DESCRIPTOR(ITF_NUM_HID, 5, HID_ITF_PROTOCOL_NONE, sizeof(s_hid_report_descriptor),
                       EPNUM_HID, CFG_TUD_HID_EP_BUFSIZE, CONFIG_ROVER_HID_POLL_INTERVAL_MS),
#ifdef CONFIG_ROVER_USB_XBOX
    ROVER_XINPUT_DESCRIPTOR(ITF_NUM_XINPUT, 6, EPNUM_XINPUT_IN, EPNUM_XINPUT_OUT, CONFIG_ROVER_XBOX_POLL_INTERVAL_MS),
#endif
};

static const char *s_string_descriptors[] = {
    (const char[]){ 0x09, 0x04 },     /* 0: English (US) */
    CONFIG_ROVER_USB_MANUFACTURER,    /* 1: Manufacturer */
    CONFIG_ROVER_USB_PRODUCT,         /* 2: Product */
    "RV0001",                         /* 3: Serial */
    "RoverInput Control Port",        /* 4: CDC Interface */
    "RoverInput HID Keyboard+Mouse",  /* 5: HID Interface */
#ifdef CONFIG_ROVER_USB_XBOX
    "RoverInput Xbox 360 Controller", /* 6: XInput Interface */
#endif
};
#else
enum {
    ITF_NUM_HID = 0,
#ifdef CONFIG_ROVER_USB_XBOX
    ITF_NUM_XINPUT,
#endif
    ITF_NUM_TOTAL
};

#define EPNUM_HID            0x81
#ifdef CONFIG_ROVER_USB_XBOX
#define EPNUM_XINPUT_IN      0x82
#define EPNUM_XINPUT_OUT     0x02
#define TUSB_DESC_TOTAL_LEN  (TUD_CONFIG_DESC_LEN + TUD_HID_DESC_LEN + ROVER_XINPUT_DESC_LEN)
#else
#define TUSB_DESC_TOTAL_LEN  (TUD_CONFIG_DESC_LEN + TUD_HID_DESC_LEN)
#endif

static const tusb_desc_device_t s_device_descriptor = {
    .bLength            = sizeof(tusb_desc_device_t),
    .bDescriptorType    = TUSB_DESC_DEVICE,
    .bcdUSB             = ROVER_USB_BCD_USB,
    .bDeviceClass       = 0x00,
    .bDeviceSubClass    = 0x00,
    .bDeviceProtocol    = 0x00,
    .bMaxPacketSize0    = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor           = CONFIG_ROVER_USB_VID,
    .idProduct          = CONFIG_ROVER_USB_PID,
    .bcdDevice          = ROVER_USB_BCD_DEVICE,
    .iManufacturer      = 0x01,
    .iProduct           = 0x02,
    .iSerialNumber      = 0x03,
    .bNumConfigurations = 0x01,
};

static const uint8_t s_configuration_descriptor[] = {
    TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_TOTAL, 0, TUSB_DESC_TOTAL_LEN, TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP, 100),
    TUD_HID_DESCRIPTOR(ITF_NUM_HID, 4, HID_ITF_PROTOCOL_NONE, sizeof(s_hid_report_descriptor),
                       EPNUM_HID, CFG_TUD_HID_EP_BUFSIZE, CONFIG_ROVER_HID_POLL_INTERVAL_MS),
#ifdef CONFIG_ROVER_USB_XBOX
    ROVER_XINPUT_DESCRIPTOR(ITF_NUM_XINPUT, 5, EPNUM_XINPUT_IN, EPNUM_XINPUT_OUT, CONFIG_ROVER_XBOX_POLL_INTERVAL_MS),
#endif
};

static const char *s_string_descriptors[] = {
    (const char[]){ 0x09, 0x04 },     /* 0: English (US) */
    CONFIG_ROVER_USB_MANUFACTURER,    /* 1: Manufacturer */
    CONFIG_ROVER_USB_PRODUCT,         /* 2: Product */
    "RV0001",                         /* 3: Serial */
    "RoverInput HID Keyboard+Mouse",  /* 4: HID Interface */
#ifdef CONFIG_ROVER_USB_XBOX
    "RoverInput Xbox 360 Controller", /* 5: XInput Interface */
#endif
};
#endif

/* ---- TinyUSB HID required callbacks ---- */

uint8_t const *tud_hid_descriptor_report_cb(uint8_t instance)
{
    (void)instance;
    return s_hid_report_descriptor;
}

uint16_t tud_hid_get_report_cb(
    uint8_t instance,
    uint8_t report_id,
    hid_report_type_t report_type,
    uint8_t *buffer,
    uint16_t reqlen
)
{
    (void)instance;
    (void)report_id;
    (void)report_type;
    (void)buffer;
    (void)reqlen;
    return 0;
}

void tud_hid_set_report_cb(
    uint8_t instance,
    uint8_t report_id,
    hid_report_type_t report_type,
    uint8_t const *buffer,
    uint16_t bufsize
)
{
    /* Host LED status (NumLock/CapsLock/ScrollLock) arrives here; ignore safely. */
    (void)instance;
    (void)report_id;
    (void)report_type;
    (void)buffer;
    (void)bufsize;
}

/* ---- Thread-safe HID state & delivery ---- */

static SemaphoreHandle_t s_hid_lock = NULL;
static uint8_t s_cur_modifiers = 0;
static uint8_t s_cur_keys[ROVER_MAX_KEYS] = { 0 };
static uint8_t s_cur_buttons = 0;
static int64_t s_last_activity_ms = 0;

static int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000LL;
}

static bool wait_hid_ready(uint32_t timeout_ms)
{
    int64_t deadline = now_ms() + (int64_t)timeout_ms;
    while (!tud_hid_ready()) {
        if (!tud_mounted() || now_ms() >= deadline) {
            return false;
        }
        esp_rom_delay_us(200);
    }
    return true;
}

static bool send_keyboard_locked(uint8_t modifiers, const uint8_t keys[ROVER_MAX_KEYS])
{
    if (!tud_mounted() || !wait_hid_ready(6)) {
        return false;
    }
    uint8_t report[8];
    report[0] = modifiers;
    report[1] = 0x00;
    memcpy(&report[2], keys, ROVER_MAX_KEYS);
    bool ok = tud_hid_report(ROVER_HID_REPORT_ID_KEYBOARD, report, sizeof(report));
    if (ok) {
        s_cur_modifiers = modifiers;
        memcpy(s_cur_keys, keys, ROVER_MAX_KEYS);
    }
    return ok;
}

static bool send_mouse_locked(uint8_t buttons, int16_t dx, int16_t dy, int8_t wheel)
{
    if (!tud_mounted() || !wait_hid_ready(6)) {
        return false;
    }
    rover_hid_mouse_report_t report = {
        .buttons = (uint8_t)(buttons & 0x1FU),
        .x       = dx,
        .y       = dy,
        .wheel   = wheel,
    };
    bool ok = tud_hid_report(ROVER_HID_REPORT_ID_MOUSE, &report, sizeof(report));
    if (ok) {
        s_cur_buttons = report.buttons;
    }
    return ok;
}

esp_err_t rover_usb_hid_init(void)
{
    if (s_hid_lock == NULL) {
        s_hid_lock = xSemaphoreCreateMutex();
        if (s_hid_lock == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }

#ifdef TINYUSB_DEFAULT_CONFIG
    tinyusb_config_t tusb_cfg = TINYUSB_DEFAULT_CONFIG();
    tusb_cfg.descriptor.device = &s_device_descriptor;
    tusb_cfg.descriptor.full_speed_config = s_configuration_descriptor;
    tusb_cfg.descriptor.string = s_string_descriptors;
    tusb_cfg.descriptor.string_count = sizeof(s_string_descriptors) / sizeof(s_string_descriptors[0]);
#else
    const tinyusb_config_t tusb_cfg = {
        .device_descriptor = &s_device_descriptor,
        .string_descriptor = s_string_descriptors,
        .string_descriptor_count = sizeof(s_string_descriptors) / sizeof(s_string_descriptors[0]),
        .external_phy = false,
        .configuration_descriptor = s_configuration_descriptor,
    };
#endif

    esp_err_t err = tinyusb_driver_install(&tusb_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "tinyusb_driver_install failed: %s", esp_err_to_name(err));
        return err;
    }

    s_last_activity_ms = now_ms();
    ESP_LOGI(
        TAG,
        "USB HID initialized (VID=0x%04X PID=0x%04X, poll=%dms, USB_CDC=%s, XBOX=%s)",
        CONFIG_ROVER_USB_VID,
        CONFIG_ROVER_USB_PID,
        CONFIG_ROVER_HID_POLL_INTERVAL_MS,
#ifdef CONFIG_ROVER_TRANSPORT_USB_CDC
        "ON",
#else
        "OFF",
#endif
#ifdef CONFIG_ROVER_USB_XBOX
        "ON"
#else
        "OFF"
#endif
    );
    return ESP_OK;
}

bool rover_usb_hid_is_mounted(void)
{
    return tud_mounted();
}

bool rover_usb_hid_send_keyboard(uint8_t modifiers, const uint8_t keys[ROVER_MAX_KEYS])
{
    if (s_hid_lock == NULL) {
        return false;
    }
    bool ok = false;
    if (xSemaphoreTake(s_hid_lock, pdMS_TO_TICKS(20)) == pdTRUE) {
        ok = send_keyboard_locked(modifiers, keys);
        s_last_activity_ms = now_ms();
        xSemaphoreGive(s_hid_lock);
    }
    return ok;
}

bool rover_usb_hid_send_mouse(uint8_t buttons, int16_t dx, int16_t dy, int8_t wheel)
{
    if (s_hid_lock == NULL) {
        return false;
    }
    bool ok = false;
    if (xSemaphoreTake(s_hid_lock, pdMS_TO_TICKS(20)) == pdTRUE) {
        ok = send_mouse_locked(buttons, dx, dy, wheel);
        s_last_activity_ms = now_ms();
        xSemaphoreGive(s_hid_lock);
    }
    return ok;
}

uint8_t rover_usb_hid_apply_frame(const rover_frame_t *frame)
{
    if (frame == NULL || s_hid_lock == NULL) {
        return ROVER_STATUS_HID_NOT_READY;
    }

    uint8_t status = ROVER_STATUS_OK;
    if (xSemaphoreTake(s_hid_lock, pdMS_TO_TICKS(20)) != pdTRUE) {
        return ROVER_STATUS_HID_NOT_READY;
    }

    s_last_activity_ms = now_ms();

    switch (frame->cmd) {
        case ROVER_CMD_PING:
            status = tud_mounted() ? ROVER_STATUS_OK : ROVER_STATUS_HID_NOT_READY;
            break;

        case ROVER_CMD_KEY_STATE:
            if (!send_keyboard_locked(frame->modifiers, frame->keys)) {
                status = ROVER_STATUS_HID_NOT_READY;
            }
            break;

        case ROVER_CMD_MOUSE_REL:
            if (!send_mouse_locked(frame->buttons, frame->dx, frame->dy, frame->wheel)) {
                status = ROVER_STATUS_HID_NOT_READY;
            }
            break;

        case ROVER_CMD_SYNC_STATE: {
            bool kbd_changed = (frame->modifiers != s_cur_modifiers)
                || (memcmp(frame->keys, s_cur_keys, ROVER_MAX_KEYS) != 0);
            bool mouse_needed = (frame->buttons != s_cur_buttons)
                || (frame->dx != 0)
                || (frame->dy != 0)
                || (frame->wheel != 0);

            if (kbd_changed && !send_keyboard_locked(frame->modifiers, frame->keys)) {
                status = ROVER_STATUS_HID_NOT_READY;
            }
            if (status == ROVER_STATUS_OK && mouse_needed
                && !send_mouse_locked(frame->buttons, frame->dx, frame->dy, frame->wheel)) {
                status = ROVER_STATUS_HID_NOT_READY;
            }
            break;
        }

        case ROVER_CMD_RELEASE_ALL: {
            const uint8_t empty_keys[ROVER_MAX_KEYS] = { 0 };
            bool ok_kbd = send_keyboard_locked(0, empty_keys);
            bool ok_mse = send_mouse_locked(0, 0, 0, 0);
            bool ok_gp = true;
#ifdef CONFIG_ROVER_USB_XBOX
            ok_gp = rover_xinput_release_all();
#endif
            if (!ok_kbd || !ok_mse || !ok_gp) {
                status = ROVER_STATUS_HID_NOT_READY;
            }
            break;
        }

        case ROVER_CMD_GAMEPAD:
#ifdef CONFIG_ROVER_USB_XBOX
            if (!rover_xinput_send_report(
                    frame->gp_buttons,
                    frame->gp_lt,
                    frame->gp_rt,
                    frame->gp_lx,
                    frame->gp_ly,
                    frame->gp_rx,
                    frame->gp_ry
                )) {
                status = ROVER_STATUS_HID_NOT_READY;
            }
#else
            status = ROVER_STATUS_UNKNOWN_CMD;
#endif
            break;

        default:
            status = ROVER_STATUS_UNKNOWN_CMD;
            break;
    }

    xSemaphoreGive(s_hid_lock);
    return status;
}

void rover_usb_hid_release_all(void)
{
    if (s_hid_lock == NULL) {
        return;
    }
    if (xSemaphoreTake(s_hid_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
        const uint8_t empty_keys[ROVER_MAX_KEYS] = { 0 };
        send_keyboard_locked(0, empty_keys);
        send_mouse_locked(0, 0, 0, 0);
#ifdef CONFIG_ROVER_USB_XBOX
        rover_xinput_release_all();
#endif
        xSemaphoreGive(s_hid_lock);
    }
}

int64_t rover_usb_hid_last_activity_ms(void)
{
    return s_last_activity_ms;
}

bool rover_usb_hid_has_active_inputs(void)
{
    if (s_hid_lock == NULL) {
        return false;
    }
    bool active = false;
    if (xSemaphoreTake(s_hid_lock, pdMS_TO_TICKS(10)) == pdTRUE) {
        active = (s_cur_modifiers != 0) || (s_cur_buttons != 0);
        for (size_t i = 0; !active && i < ROVER_MAX_KEYS; ++i) {
            if (s_cur_keys[i] != 0) {
                active = true;
            }
        }
#ifdef CONFIG_ROVER_USB_XBOX
        if (!active && rover_xinput_has_active_inputs()) {
            active = true;
        }
#endif
        xSemaphoreGive(s_hid_lock);
    }
    return active;
}
