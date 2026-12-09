#include "rover_transport_wifi.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

#include "rover_protocol.h"
#include "rover_usb_hid.h"

static const char *TAG = "rover_wifi";

#define WIFI_CONNECTED_BIT       BIT0
#define ROVER_DISCOVERY_PROBE    "ROVER_DISCOVER_V1"

static EventGroupHandle_t s_wifi_events = NULL;
static int s_retry_count = 0;
static char s_current_ip[16] = "0.0.0.0";

static void wifi_event_handler(
    void *arg,
    esp_event_base_t event_base,
    int32_t event_id,
    void *event_data
)
{
    (void)arg;
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        xEventGroupClearBits(s_wifi_events, WIFI_CONNECTED_BIT);
        rover_usb_hid_release_all();
        if (CONFIG_ROVER_WIFI_MAX_RETRY == 0 || s_retry_count < CONFIG_ROVER_WIFI_MAX_RETRY) {
            s_retry_count++;
            ESP_LOGW(TAG, "Wi-Fi disconnected; reconnecting (attempt %d)...", s_retry_count);
            esp_wifi_connect();
        } else {
            ESP_LOGE(TAG, "Wi-Fi reconnect limit (%d) reached", CONFIG_ROVER_WIFI_MAX_RETRY);
        }
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *event = (const ip_event_got_ip_t *)event_data;
        s_retry_count = 0;
        snprintf(s_current_ip, sizeof(s_current_ip), IPSTR, IP2STR(&event->ip_info.ip));
        ESP_LOGI(
            TAG,
            "Wi-Fi connected! IP=%s TCP port=%d UDP discovery=%d",
            s_current_ip,
            CONFIG_ROVER_WIFI_TCP_PORT,
            CONFIG_ROVER_WIFI_DISCOVERY_PORT
        );
        xEventGroupSetBits(s_wifi_events, WIFI_CONNECTED_BIT);
    }
}

typedef struct {
    int sock;
} tcp_client_ctx_t;

static void tcp_on_frame(const rover_frame_t *frame, void *user_ctx)
{
    tcp_client_ctx_t *ctx = (tcp_client_ctx_t *)user_ctx;
    uint8_t status = rover_usb_hid_apply_frame(frame);
    if (frame->cmd == ROVER_CMD_PING && ctx != NULL && ctx->sock >= 0) {
        uint8_t ack[ROVER_ACK_SIZE];
        rover_build_ack(ack, frame->cmd, frame->seq, status);
        send(ctx->sock, ack, sizeof(ack), 0);
    }
}

static void tcp_server_task(void *arg)
{
    (void)arg;

    while (1) {
        xEventGroupWaitBits(s_wifi_events, WIFI_CONNECTED_BIT, pdFALSE, pdTRUE, portMAX_DELAY);

        int listen_sock = socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
        if (listen_sock < 0) {
            ESP_LOGE(TAG, "socket() failed: errno=%d", errno);
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }

        int reuse = 1;
        setsockopt(listen_sock, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));

        struct sockaddr_in addr = { 0 };
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_ANY);
        addr.sin_port = htons(CONFIG_ROVER_WIFI_TCP_PORT);

        if (bind(listen_sock, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
            ESP_LOGE(TAG, "bind(:%d) failed: errno=%d", CONFIG_ROVER_WIFI_TCP_PORT, errno);
            close(listen_sock);
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }

        if (listen(listen_sock, 1) != 0) {
            ESP_LOGE(TAG, "listen() failed: errno=%d", errno);
            close(listen_sock);
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }

        ESP_LOGI(TAG, "TCP control server listening on port %d", CONFIG_ROVER_WIFI_TCP_PORT);

        while ((xEventGroupGetBits(s_wifi_events) & WIFI_CONNECTED_BIT) != 0) {
            struct sockaddr_in peer = { 0 };
            socklen_t peer_len = sizeof(peer);
            int client_sock = accept(listen_sock, (struct sockaddr *)&peer, &peer_len);
            if (client_sock < 0) {
                if (errno == EINTR) {
                    continue;
                }
                ESP_LOGW(TAG, "accept() error: errno=%d", errno);
                break;
            }

            int nodelay = 1;
            setsockopt(client_sock, IPPROTO_TCP, TCP_NODELAY, &nodelay, sizeof(nodelay));

            int keepalive = 1;
            int keepidle = 5;
            int keepintvl = 2;
            int keepcnt = 3;
            setsockopt(client_sock, SOL_SOCKET, SO_KEEPALIVE, &keepalive, sizeof(keepalive));
            setsockopt(client_sock, IPPROTO_TCP, TCP_KEEPIDLE, &keepidle, sizeof(keepidle));
            setsockopt(client_sock, IPPROTO_TCP, TCP_KEEPINTVL, &keepintvl, sizeof(keepintvl));
            setsockopt(client_sock, IPPROTO_TCP, TCP_KEEPCNT, &keepcnt, sizeof(keepcnt));

            char peer_ip[16] = { 0 };
            inet_ntoa_r(peer.sin_addr, peer_ip, sizeof(peer_ip) - 1);
            ESP_LOGI(TAG, "Client connected from %s:%u", peer_ip, (unsigned)ntohs(peer.sin_port));

            rover_parser_t parser;
            rover_parser_init(&parser);
            tcp_client_ctx_t ctx = { .sock = client_sock };

            uint8_t rx_buf[256];
            while (1) {
                int len = recv(client_sock, rx_buf, sizeof(rx_buf), 0);
                if (len > 0) {
                    rover_parser_feed(&parser, rx_buf, (size_t)len, tcp_on_frame, &ctx);
                } else {
                    if (len < 0) {
                        ESP_LOGW(TAG, "recv() closed: errno=%d", errno);
                    } else {
                        ESP_LOGI(TAG, "Client %s disconnected cleanly", peer_ip);
                    }
                    break;
                }
            }

            close(client_sock);
            rover_usb_hid_release_all();
        }

        close(listen_sock);
    }
}

#if CONFIG_ROVER_WIFI_DISCOVERY_PORT > 0
static void udp_discovery_task(void *arg)
{
    (void)arg;
    const size_t probe_len = strlen(ROVER_DISCOVERY_PROBE);

    while (1) {
        xEventGroupWaitBits(s_wifi_events, WIFI_CONNECTED_BIT, pdFALSE, pdTRUE, portMAX_DELAY);

        int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
        if (sock < 0) {
            ESP_LOGE(TAG, "UDP discovery socket() failed: errno=%d", errno);
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }

        int reuse = 1;
        setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));

        struct sockaddr_in addr = { 0 };
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_ANY);
        addr.sin_port = htons(CONFIG_ROVER_WIFI_DISCOVERY_PORT);

        if (bind(sock, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
            ESP_LOGE(TAG, "UDP discovery bind(:%d) failed: errno=%d", CONFIG_ROVER_WIFI_DISCOVERY_PORT, errno);
            close(sock);
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }

        struct timeval tv = { .tv_sec = 2, .tv_usec = 0 };
        setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        ESP_LOGI(TAG, "UDP auto-discovery listening on port %d", CONFIG_ROVER_WIFI_DISCOVERY_PORT);

        char rx[64];
        char reply[192];
        while ((xEventGroupGetBits(s_wifi_events) & WIFI_CONNECTED_BIT) != 0) {
            struct sockaddr_in peer = { 0 };
            socklen_t peer_len = sizeof(peer);
            int n = recvfrom(sock, rx, sizeof(rx) - 1, 0, (struct sockaddr *)&peer, &peer_len);
            if (n <= 0) {
                continue;
            }
            rx[n] = '\0';
            if ((size_t)n >= probe_len && memcmp(rx, ROVER_DISCOVERY_PROBE, probe_len) == 0) {
                int rlen = snprintf(
                    reply,
                    sizeof(reply),
                    "{\"device\":\"RoverInput\",\"ver\":1,\"ip\":\"%s\",\"tcp_port\":%d,"
                    "\"vid\":\"%04X\",\"pid\":\"%04X\",\"hid_ready\":%s,\"xbox\":%s}",
                    s_current_ip,
                    CONFIG_ROVER_WIFI_TCP_PORT,
                    (unsigned)CONFIG_ROVER_USB_VID,
                    (unsigned)CONFIG_ROVER_USB_PID,
                    rover_usb_hid_is_mounted() ? "true" : "false",
#ifdef CONFIG_ROVER_USB_XBOX
                    "true"
#else
                    "false"
#endif
                );
                if (rlen > 0 && (size_t)rlen < sizeof(reply)) {
                    sendto(sock, reply, (size_t)rlen, 0, (struct sockaddr *)&peer, peer_len);
                }
            }
        }

        close(sock);
    }
}
#endif

esp_err_t rover_transport_wifi_start(void)
{
    if (strlen(CONFIG_ROVER_WIFI_SSID) == 0) {
        ESP_LOGE(
            TAG,
            "CONFIG_ROVER_WIFI_SSID is empty! Set it in sdkconfig.wifi.local or via idf.py menuconfig."
        );
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    s_wifi_events = xEventGroupCreate();
    if (s_wifi_events == NULL) {
        return ESP_ERR_NO_MEM;
    }

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_t *sta_netif = esp_netif_create_default_wifi_sta();

#if CONFIG_ROVER_WIFI_USE_STATIC_IP
    ESP_ERROR_CHECK(esp_netif_dhcpc_stop(sta_netif));
    esp_netif_ip_info_t ip_info = { 0 };
    ESP_ERROR_CHECK(esp_netif_str_to_ip4(CONFIG_ROVER_WIFI_STATIC_IP, &ip_info.ip));
    ESP_ERROR_CHECK(esp_netif_str_to_ip4(CONFIG_ROVER_WIFI_GATEWAY, &ip_info.gw));
    ESP_ERROR_CHECK(esp_netif_str_to_ip4(CONFIG_ROVER_WIFI_NETMASK, &ip_info.netmask));
    ESP_ERROR_CHECK(esp_netif_set_ip_info(sta_netif, &ip_info));
    ESP_LOGI(TAG, "Configured static IPv4: %s", CONFIG_ROVER_WIFI_STATIC_IP);
#else
    (void)sta_netif;
#endif

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL));

    wifi_config_t wifi_cfg = { 0 };
    strncpy((char *)wifi_cfg.sta.ssid, CONFIG_ROVER_WIFI_SSID, sizeof(wifi_cfg.sta.ssid) - 1);
    strncpy((char *)wifi_cfg.sta.password, CONFIG_ROVER_WIFI_PASSWORD, sizeof(wifi_cfg.sta.password) - 1);
    wifi_cfg.sta.threshold.authmode =
        (strlen(CONFIG_ROVER_WIFI_PASSWORD) > 0) ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    wifi_cfg.sta.pmf_cfg.capable = true;
    wifi_cfg.sta.pmf_cfg.required = false;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_cfg));
    ESP_ERROR_CHECK(esp_wifi_start());
    /* Disable Wi-Fi modem sleep to keep real-time HID latency at ~1-3ms. */
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));

    BaseType_t ok = xTaskCreate(tcp_server_task, "rover_tcp", 4096, NULL, 6, NULL);
    if (ok != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

#if CONFIG_ROVER_WIFI_DISCOVERY_PORT > 0
    ok = xTaskCreate(udp_discovery_task, "rover_disc", 3072, NULL, 4, NULL);
    if (ok != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
#endif

    ESP_LOGI(TAG, "Wi-Fi transport connecting to SSID '%s'...", CONFIG_ROVER_WIFI_SSID);
    return ESP_OK;
}
