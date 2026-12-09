#include "rover_transport_cdc.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "tusb_cdc_acm.h"

#include "rover_protocol.h"
#include "rover_usb_hid.h"

static const char *TAG = "rover_cdc";

#define ROVER_CDC_STREAM_BUF_BYTES 1024U

static StreamBufferHandle_t s_rx_stream = NULL;
static rover_parser_t s_parser;

static void cdc_on_frame(const rover_frame_t *frame, void *user_ctx)
{
    (void)user_ctx;
    uint8_t status = rover_usb_hid_apply_frame(frame);
    if (frame->cmd == ROVER_CMD_PING) {
        uint8_t ack[ROVER_ACK_SIZE];
        rover_build_ack(ack, frame->cmd, frame->seq, status);
        tinyusb_cdcacm_write_queue(TINYUSB_CDC_ACM_0, ack, sizeof(ack));
        tinyusb_cdcacm_write_flush(TINYUSB_CDC_ACM_0, pdMS_TO_TICKS(10));
    }
}

static void cdc_rx_callback(int itf, cdcacm_event_t *event)
{
    (void)event;
    uint8_t tmp[CONFIG_TINYUSB_CDC_RX_BUFSIZE];
    size_t rx_size = 0;
    esp_err_t ret = tinyusb_cdcacm_read((tinyusb_cdcacm_itf_t)itf, tmp, sizeof(tmp), &rx_size);
    if (ret == ESP_OK && rx_size > 0 && s_rx_stream != NULL) {
        /* Never block inside the TinyUSB task context. */
        xStreamBufferSend(s_rx_stream, tmp, rx_size, 0);
    }
}

static void cdc_line_state_callback(int itf, cdcacm_event_t *event)
{
    (void)itf;
    bool dtr = event->line_state_changed_data.dtr;
    if (!dtr && rover_usb_hid_has_active_inputs()) {
        /* Host closed the serial port: immediately release held keys/buttons. */
        ESP_LOGI(TAG, "USB CDC host disconnected (DTR=0); releasing all inputs");
        rover_usb_hid_release_all();
    }
}

static void cdc_worker_task(void *arg)
{
    (void)arg;
    uint8_t buf[128];
    rover_parser_init(&s_parser);

    while (1) {
        size_t n = xStreamBufferReceive(s_rx_stream, buf, sizeof(buf), portMAX_DELAY);
        if (n > 0) {
            rover_parser_feed(&s_parser, buf, n, cdc_on_frame, NULL);
        }
    }
}

esp_err_t rover_transport_cdc_start(void)
{
    s_rx_stream = xStreamBufferCreate(ROVER_CDC_STREAM_BUF_BYTES, 1);
    if (s_rx_stream == NULL) {
        return ESP_ERR_NO_MEM;
    }

    const tinyusb_config_cdcacm_t acm_cfg = {
        .usb_dev = TINYUSB_USBDEV_0,
        .cdc_port = TINYUSB_CDC_ACM_0,
        .rx_unread_buf_sz = CONFIG_TINYUSB_CDC_RX_BUFSIZE,
        .callback_rx = &cdc_rx_callback,
        .callback_rx_wanted_char = NULL,
        .callback_line_state_changed = &cdc_line_state_callback,
        .callback_line_coding_changed = NULL,
    };

    esp_err_t err = tusb_cdc_acm_init(&acm_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "tusb_cdc_acm_init failed: %s", esp_err_to_name(err));
        return err;
    }

    BaseType_t ok = xTaskCreate(cdc_worker_task, "rover_cdc", 4096, NULL, 6, NULL);
    if (ok != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "USB CDC transport started (single-cable virtual COM port)");
    return ESP_OK;
}
