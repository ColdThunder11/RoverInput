#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include "rover_usb_hid.h"

#if CONFIG_ROVER_TRANSPORT_USB_CDC
#include "rover_transport_cdc.h"
#endif

#if CONFIG_ROVER_TRANSPORT_WIFI
#include "rover_transport_wifi.h"
#endif

#if !CONFIG_ROVER_TRANSPORT_USB_CDC && !CONFIG_ROVER_TRANSPORT_WIFI
#error "Enable at least one transport: CONFIG_ROVER_TRANSPORT_USB_CDC or CONFIG_ROVER_TRANSPORT_WIFI"
#endif

static const char *TAG = "rover_main";

void app_main(void)
{
    ESP_LOGI(TAG, "RoverInput starting (ESP32-S3 USB HID Controller)");
    ESP_ERROR_CHECK(rover_usb_hid_init());

#if CONFIG_ROVER_TRANSPORT_USB_CDC
    ESP_ERROR_CHECK(rover_transport_cdc_start());
#endif

#if CONFIG_ROVER_TRANSPORT_WIFI
    ESP_ERROR_CHECK(rover_transport_wifi_start());
#endif

#ifdef CONFIG_ROVER_TRANSPORT_USB_CDC
#define ROVER_USB_CDC_STR "ON"
#else
#define ROVER_USB_CDC_STR "OFF"
#endif

#ifdef CONFIG_ROVER_TRANSPORT_WIFI
#define ROVER_WIFI_STR "ON"
#else
#define ROVER_WIFI_STR "OFF"
#endif

#ifdef CONFIG_ROVER_USB_XBOX
#define ROVER_XBOX_STR "ON"
#else
#define ROVER_XBOX_STR "OFF"
#endif

    ESP_LOGI(
        TAG,
        "RoverInput ready | transports: USB_CDC=%s, WIFI=%s | XBOX=%s | watchdog=%dms",
        ROVER_USB_CDC_STR,
        ROVER_WIFI_STR,
        ROVER_XBOX_STR,
        CONFIG_ROVER_WATCHDOG_MS
    );

    /* Safety watchdog: release all held inputs if host stops sending frames/heartbeats. */
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(50));
#if CONFIG_ROVER_WATCHDOG_MS > 0
        if (rover_usb_hid_has_active_inputs()) {
            int64_t idle_ms = (esp_timer_get_time() / 1000LL) - rover_usb_hid_last_activity_ms();
            if (idle_ms >= CONFIG_ROVER_WATCHDOG_MS) {
                ESP_LOGW(TAG, "Watchdog timeout (%lld ms idle); releasing all inputs", (long long)idle_ms);
                rover_usb_hid_release_all();
            }
        }
#endif
    }
}
