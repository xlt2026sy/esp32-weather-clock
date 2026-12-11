#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

/* 初始化并启动 STA（含断线重连）；SSID 为空时直接返回 ESP_OK 并离线运行 */
esp_err_t app_wifi_start(void);

bool app_wifi_is_connected(void);

/* 阻塞等待联网成功；返回 true 表示已连上 */
bool app_wifi_wait_connected(uint32_t timeout_ms);

/* 主动断开（调试用） */
void app_wifi_disconnect(void);
