# 单一 main 组件：骨架固件的全部源文件都在 firmware/main/
idf_component_register(
    SRCS
        "main.c"
        "app_wifi.c"
        "time_source.c"
        "clock_state.c"
        "weather.c"
        "display.c"
        "display_stub.c"
        "keypad.c"
        "keypad_gpio.c"
        "hid_kb.c"
        "hid_kb_ble.c"
    INCLUDE_DIRS
        "."
    REQUIRES
        esp_wifi
        esp_event
        esp_netif
        esp_http_client
        esp-tls
        lwip
        nvs_flash
        json
        mbedtls
        spi_flash
        esp_psram
        esp_timer
        # 4x4 键盘 GPIO 扫描（keypad_gpio.c）
        esp_driver_gpio
        # BLE 控制器 + NimBLE host（hid_kb_ble.c）
        bt
        # IDF 自带的 HID over GATT device 侧（仍是无 managed component 约束）
        esp_hid
)
