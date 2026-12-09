set(ROVER_SRCS
    "app_main.c"
    "rover_protocol.c"
    "rover_usb_hid.c"
)

if(CONFIG_ROVER_USB_XBOX)
    list(APPEND ROVER_SRCS "rover_usb_xinput.c")
endif()

if(CONFIG_ROVER_TRANSPORT_USB_CDC)
    list(APPEND ROVER_SRCS "rover_transport_cdc.c")
endif()

if(CONFIG_ROVER_TRANSPORT_WIFI)
    list(APPEND ROVER_SRCS "rover_transport_wifi.c")
endif()

idf_component_register(
    SRCS ${ROVER_SRCS}
    INCLUDE_DIRS "."
    REQUIRES
        esp_timer
        espressif__esp_tinyusb
        esp_wifi
        esp_event
        esp_netif
        nvs_flash
        lwip
)
