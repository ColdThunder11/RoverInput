#include "rover_usb_xinput.h"

#include <string.h>

#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "sdkconfig.h"

#include "device/usbd_pvt.h"
#include "tusb.h"

static const char *TAG = "rover_xinput";

#define XINPUT_REPORT_SIZE 20U
#define XINPUT_EP_BUFSIZE  32U

/* Interface number assigned to Xbox 360 XInput in rover_usb_hid.c:
 *   CDC enabled:  ITF 0,1 = CDC, ITF 2 = HID, ITF 3 = XInput
 *   CDC disabled: ITF 0 = HID,   ITF 1 = XInput
 */
#ifdef CONFIG_ROVER_TRANSPORT_USB_CDC
#define ROVER_XINPUT_ITF_NUM 3U
#else
#define ROVER_XINPUT_ITF_NUM 1U
#endif

/* Microsoft OS 2.0 Descriptor Set so Windows 10/11 automatically binds built-in
 * xusb22.sys (USB\MS_COMP_XUSB10) to the composite XInput interface driverlessly.
 */
#define ROVER_VENDOR_CODE_MS_OS_20  0x01U
#define MS_OS_20_DESC_TOTAL_LEN     46U
#define BOS_DESC_TOTAL_LEN          (TUD_BOS_DESC_LEN + TUD_BOS_MICROSOFT_OS_DESC_LEN)

static const uint8_t s_bos_descriptor[] = {
    TUD_BOS_DESCRIPTOR(BOS_DESC_TOTAL_LEN, 1),
    TUD_BOS_MS_OS_20_DESCRIPTOR(MS_OS_20_DESC_TOTAL_LEN, ROVER_VENDOR_CODE_MS_OS_20),
};

static uint8_t s_ms_os_20_descriptor[] = {
    /* Set Header (10 bytes): Windows 8.1+ (0x06030000), total length = 46 */
    U16_TO_U8S_LE(0x000A), U16_TO_U8S_LE(0x0000),
    U32_TO_U8S_LE(0x06030000),
    U16_TO_U8S_LE(MS_OS_20_DESC_TOTAL_LEN),

    /* Configuration Subset Header (8 bytes): 0-based config index 0, subset len = 36 */
    U16_TO_U8S_LE(0x0008), U16_TO_U8S_LE(0x0001),
    0x00, 0x00,
    U16_TO_U8S_LE(36),

    /* Function Subset Header (8 bytes): targets XInput interface, subset len = 28 */
    U16_TO_U8S_LE(0x0008), U16_TO_U8S_LE(0x0002),
    ROVER_XINPUT_ITF_NUM, 0x00,
    U16_TO_U8S_LE(28),

    /* Feature Compatible ID Descriptor (20 bytes): "XUSB10" -> binds xusb22.sys */
    U16_TO_U8S_LE(0x0014), U16_TO_U8S_LE(0x0003),
    'X', 'U', 'S', 'B', '1', '0', 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

_Static_assert(sizeof(s_ms_os_20_descriptor) == MS_OS_20_DESC_TOTAL_LEN, "MS OS 2.0 descriptor length mismatch");

uint8_t const *tud_descriptor_bos_cb(void)
{
    return s_bos_descriptor;
}

bool tud_vendor_control_xfer_cb(
    uint8_t rhport,
    uint8_t stage,
    tusb_control_request_t const *request
)
{
    if (stage != CONTROL_STAGE_SETUP) {
        return true;
    }
    if (request->bRequest == ROVER_VENDOR_CODE_MS_OS_20 && request->wIndex == 0x0007U) {
        return tud_control_xfer(rhport, request, s_ms_os_20_descriptor, sizeof(s_ms_os_20_descriptor));
    }
    return false;
}

typedef struct __attribute__((packed)) {
    uint8_t  report_id;   /* 0x00 */
    uint8_t  report_len;  /* 0x14 (20 bytes) */
    uint16_t buttons;     /* XINPUT_GAMEPAD_* bitmask */
    uint8_t  lt;          /* Left trigger  0..255 */
    uint8_t  rt;          /* Right trigger 0..255 */
    int16_t  lx;          /* Left stick X  -32768..32767 */
    int16_t  ly;          /* Left stick Y  -32768..32767 */
    int16_t  rx;          /* Right stick X -32768..32767 */
    int16_t  ry;          /* Right stick Y -32768..32767 */
    uint8_t  reserved[6];
} rover_xinput_report_t;

_Static_assert(sizeof(rover_xinput_report_t) == XINPUT_REPORT_SIZE, "XInput report must be 20 bytes");

static uint8_t s_itf_num = 0xFF;
static uint8_t s_ep_in = 0;
static uint8_t s_ep_out = 0;

CFG_TUSB_MEM_SECTION CFG_TUSB_MEM_ALIGN static uint8_t s_in_buf[XINPUT_EP_BUFSIZE];
CFG_TUSB_MEM_SECTION CFG_TUSB_MEM_ALIGN static uint8_t s_out_buf[XINPUT_EP_BUFSIZE];

static rover_xinput_report_t s_cur_report = {
    .report_id = 0x00,
    .report_len = XINPUT_REPORT_SIZE,
};
static uint8_t s_rumble_left = 0;
static uint8_t s_rumble_right = 0;
static uint8_t s_led_pattern = 0;

/* ---- Custom TinyUSB Class Driver for Xbox 360 XInput ---- */

static void xinput_init(void)
{
    s_itf_num = 0xFF;
    s_ep_in = 0;
    s_ep_out = 0;
    memset(s_in_buf, 0, sizeof(s_in_buf));
    memset(s_out_buf, 0, sizeof(s_out_buf));
}

static bool xinput_deinit(void)
{
    s_itf_num = 0xFF;
    s_ep_in = 0;
    s_ep_out = 0;
    return true;
}

static void xinput_reset(uint8_t rhport)
{
    (void)rhport;
    s_itf_num = 0xFF;
    s_ep_in = 0;
    s_ep_out = 0;
}

static uint16_t xinput_open(uint8_t rhport, tusb_desc_interface_t const *desc_intf, uint16_t max_len)
{
    if (desc_intf->bInterfaceClass != 0xFF
        || desc_intf->bInterfaceSubClass != 0x5D
        || desc_intf->bInterfaceProtocol != 0x01) {
        return 0;
    }

    uint16_t drv_len = sizeof(tusb_desc_interface_t);
    uint8_t const *p_desc = tu_desc_next(desc_intf);

    /* Walk the XInput vendor-specific class descriptor (0x21) + IN/OUT endpoints. */
    uint8_t found_eps = 0;
    while (drv_len < max_len && found_eps < desc_intf->bNumEndpoints) {
        uint8_t dlen = tu_desc_len(p_desc);
        uint8_t dtype = tu_desc_type(p_desc);
        if (dlen == 0 || (uint16_t)(drv_len + dlen) > max_len) {
            break;
        }
        if (dtype == TUSB_DESC_ENDPOINT) {
            tusb_desc_endpoint_t const *desc_ep = (tusb_desc_endpoint_t const *)p_desc;
            if (!usbd_edpt_open(rhport, desc_ep)) {
                ESP_LOGE(TAG, "Failed to open XInput endpoint 0x%02X", desc_ep->bEndpointAddress);
                return 0;
            }
            if (tu_edpt_dir(desc_ep->bEndpointAddress) == TUSB_DIR_IN) {
                s_ep_in = desc_ep->bEndpointAddress;
            } else {
                s_ep_out = desc_ep->bEndpointAddress;
            }
            found_eps++;
        } else if (dtype == TUSB_DESC_INTERFACE) {
            break;
        }
        drv_len += dlen;
        p_desc = tu_desc_next(p_desc);
    }

    if (s_ep_in == 0 || s_ep_out == 0) {
        return 0;
    }

    s_itf_num = desc_intf->bInterfaceNumber;
    /* Arm Interrupt OUT endpoint immediately so Windows xusb22.sys LED/rumble packets succeed. */
    usbd_edpt_xfer(rhport, s_ep_out, s_out_buf, sizeof(s_out_buf), false);
    ESP_LOGI(TAG, "Xbox 360 XInput interface %u opened (EP IN=0x%02X, OUT=0x%02X)",
             (unsigned)s_itf_num, (unsigned)s_ep_in, (unsigned)s_ep_out);
    return drv_len;
}

static bool xinput_control_xfer_cb(
    uint8_t rhport,
    uint8_t stage,
    tusb_control_request_t const *request
)
{
    if (request->bmRequestType_bit.type == TUSB_REQ_TYPE_CLASS
        && request->bRequest == 0x01 /* HID GET_REPORT */) {
        if (stage == CONTROL_STAGE_SETUP) {
            return tud_control_xfer(rhport, request, &s_cur_report, sizeof(s_cur_report));
        }
        return true;
    }
    return false;
}

static bool xinput_xfer_cb(
    uint8_t rhport,
    uint8_t ep_addr,
    xfer_result_t result,
    uint32_t xferred_bytes
)
{
    if (ep_addr == s_ep_out) {
        if (result == XFER_RESULT_SUCCESS && xferred_bytes >= 3) {
            if (s_out_buf[0] == 0x00 && s_out_buf[1] == 0x08 && xferred_bytes >= 5) {
                /* Rumble command: [0x00, 0x08, 0x00, left_motor, right_motor, ...] */
                s_rumble_left = s_out_buf[3];
                s_rumble_right = s_out_buf[4];
            } else if (s_out_buf[0] == 0x01 && s_out_buf[1] == 0x03) {
                /* LED command: [0x01, 0x03, pattern] */
                s_led_pattern = s_out_buf[2];
                (void)s_led_pattern;
            }
        }
        /* Re-arm OUT transfer to accept subsequent host rumble/LED packets. */
        usbd_edpt_xfer(rhport, s_ep_out, s_out_buf, sizeof(s_out_buf), false);
    }
    return true;
}

static usbd_class_driver_t const s_xinput_driver = {
    .name            = "rover_xinput",
    .init            = xinput_init,
    .deinit          = xinput_deinit,
    .reset           = xinput_reset,
    .open            = xinput_open,
    .control_xfer_cb = xinput_control_xfer_cb,
    .xfer_cb         = xinput_xfer_cb,
    .xfer_isr        = NULL,
    .sof             = NULL,
};

usbd_class_driver_t const *usbd_app_driver_get_cb(uint8_t *driver_count)
{
    *driver_count = 1;
    return &s_xinput_driver;
}

/* ---- Public API ---- */

bool rover_xinput_ready(void)
{
    return tud_mounted() && (s_ep_in != 0) && !usbd_edpt_busy(0, s_ep_in);
}

static bool wait_xinput_ready(uint32_t timeout_ms)
{
    int64_t deadline = (esp_timer_get_time() / 1000LL) + (int64_t)timeout_ms;
    while (!rover_xinput_ready()) {
        if (!tud_mounted() || s_ep_in == 0 || (esp_timer_get_time() / 1000LL) >= deadline) {
            return false;
        }
        esp_rom_delay_us(200);
    }
    return true;
}

bool rover_xinput_send_report(
    uint16_t buttons,
    uint8_t lt,
    uint8_t rt,
    int16_t lx,
    int16_t ly,
    int16_t rx,
    int16_t ry
)
{
    if (!wait_xinput_ready(8)) {
        return false;
    }
    rover_xinput_report_t report = {
        .report_id  = 0x00,
        .report_len = XINPUT_REPORT_SIZE,
        .buttons    = buttons,
        .lt         = lt,
        .rt         = rt,
        .lx         = lx,
        .ly         = ly,
        .rx         = rx,
        .ry         = ry,
        .reserved   = { 0 },
    };

    if (!usbd_edpt_claim(0, s_ep_in)) {
        return false;
    }
    memcpy(s_in_buf, &report, sizeof(report));
    bool ok = usbd_edpt_xfer(0, s_ep_in, s_in_buf, sizeof(report), false);
    if (ok) {
        s_cur_report = report;
    } else {
        usbd_edpt_release(0, s_ep_in);
    }
    return ok;
}

bool rover_xinput_release_all(void)
{
    return rover_xinput_send_report(0, 0, 0, 0, 0, 0, 0);
}

bool rover_xinput_has_active_inputs(void)
{
    return (s_cur_report.buttons != 0)
        || (s_cur_report.lt != 0)
        || (s_cur_report.rt != 0)
        || (s_cur_report.lx != 0)
        || (s_cur_report.ly != 0)
        || (s_cur_report.rx != 0)
        || (s_cur_report.ry != 0);
}

void rover_xinput_get_rumble(uint8_t *left_motor, uint8_t *right_motor)
{
    if (left_motor != NULL) {
        *left_motor = s_rumble_left;
    }
    if (right_motor != NULL) {
        *right_motor = s_rumble_right;
    }
}
