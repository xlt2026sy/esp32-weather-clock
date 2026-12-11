#include "app_wifi.h"

#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"

#include "app_config.h"

static const char *TAG = "wifi";

#define WIFI_CONNECTED_BIT BIT0
#define WIFI_FAIL_BIT      BIT1

static EventGroupHandle_t s_events;
static TaskHandle_t s_retry_task;
static bool s_started;
static uint32_t s_retry_count;
static uint32_t s_backoff_step;   /* 0..5 -> 1,2,4,8,16,32 秒 */

static bool cfg_has_ssid(void)
{
    const char *ssid = APP_CFG_WIFI_SSID;
    return (ssid != NULL) && (ssid[0] != '\0');
}

/* 指数退避：1,2,4,8,16,32 秒，封顶 APP_CFG_WIFI_MAX_BACKOFF_MS */
static uint32_t backoff_delay_ms(uint32_t step)
{
    if (step > 5) {
        step = 5;
    }
    uint32_t ms = 1000u << step;
    return (ms > APP_CFG_WIFI_MAX_BACKOFF_MS) ? APP_CFG_WIFI_MAX_BACKOFF_MS : ms;
}

static void wifi_retry_task(void *arg)
{
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        uint32_t delay_ms = backoff_delay_ms(s_backoff_step);
        s_retry_count++;
        ESP_LOGW(TAG, "断线重连 #%lu：%lu ms 后重试", (unsigned long)s_retry_count, (unsigned long)delay_ms);
        vTaskDelay(pdMS_TO_TICKS(delay_ms));
        if (s_backoff_step < 6) {
            s_backoff_step++;
        }
        esp_err_t err = esp_wifi_connect();
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "esp_wifi_connect 失败：%s，继续排队重试", esp_err_to_name(err));
            if (s_retry_task != NULL) {
                xTaskNotifyGive(s_retry_task);
            }
        }
    }
}

static const char *disconnect_reason_str(uint8_t reason)
{
    switch (reason) {
    case WIFI_REASON_NO_AP_FOUND:      return "找不到 AP（SSID/频段？）";
    case WIFI_REASON_AUTH_FAIL:        return "认证失败（密码？）";
    case WIFI_REASON_ASSOC_FAIL:       return "关联失败";
    case WIFI_REASON_HANDSHAKE_TIMEOUT:return "四次握手超时（密码？）";
    case WIFI_REASON_BEACON_TIMEOUT:   return "信标超时（信号弱）";
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT: return "握手超时";
    default:                           return "其他原因";
    }
}

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        ESP_LOGI(TAG, "STA 启动，开始连接 SSID=\"%s\"", APP_CFG_WIFI_SSID);
        esp_wifi_connect();
        return;
    }

    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *ev = (wifi_event_sta_disconnected_t *)data;
        xEventGroupClearBits(s_events, WIFI_CONNECTED_BIT);
        ESP_LOGW(TAG, "已断开：reason=%d（%s）", ev ? ev->reason : -1,
                 disconnect_reason_str(ev ? (uint8_t)ev->reason : 0));
        if (s_retry_task != NULL) {
            xTaskNotifyGive(s_retry_task);
        }
        return;
    }

    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *ev = (ip_event_got_ip_t *)data;
        s_retry_count = 0;
        s_backoff_step = 0;
        xEventGroupSetBits(s_events, WIFI_CONNECTED_BIT);
        xEventGroupClearBits(s_events, WIFI_FAIL_BIT);
        if (ev != NULL) {
            ESP_LOGI(TAG, "联网成功：IP=" IPSTR " 网关=" IPSTR,
                     IP2STR(&ev->ip_info.ip), IP2STR(&ev->ip_info.gw));
        } else {
            ESP_LOGI(TAG, "联网成功");
        }
        return;
    }
}

esp_err_t app_wifi_start(void)
{
    if (s_started) {
        return ESP_OK;
    }

    s_events = xEventGroupCreate();
    if (s_events == NULL) {
        ESP_LOGE(TAG, "创建事件组失败");
        return ESP_ERR_NO_MEM;
    }

    if (!cfg_has_ssid()) {
        ESP_LOGW(TAG, "未配置 WiFi SSID（CONFIG_APP_WIFI_SSID 为空）—— 离线运行模式，跳过联网");
        return ESP_OK;
    }

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t init_cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init_cfg));

    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                                        &wifi_event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                                        &wifi_event_handler, NULL, NULL));

    wifi_config_t wifi_cfg = { 0 };
    strlcpy((char *)wifi_cfg.sta.ssid, APP_CFG_WIFI_SSID, sizeof(wifi_cfg.sta.ssid));
    strlcpy((char *)wifi_cfg.sta.password, APP_CFG_WIFI_PASSWORD, sizeof(wifi_cfg.sta.password));
    wifi_cfg.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
    wifi_cfg.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;

    if (strlen(APP_CFG_WIFI_PASSWORD) == 0) {
        ESP_LOGW(TAG, "WiFi 密码为空，按开放网络处理");
        wifi_cfg.sta.threshold.authmode = WIFI_AUTH_OPEN;
    }

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_cfg));

    BaseType_t ok = xTaskCreate(wifi_retry_task, "wifi_retry", 3072, NULL, 4, &s_retry_task);
    if (ok != pdPASS) {
        ESP_LOGE(TAG, "创建重连任务失败");
        return ESP_ERR_NO_MEM;
    }

    ESP_ERROR_CHECK(esp_wifi_start());
    s_started = true;
    ESP_LOGI(TAG, "WiFi STA 已启动（注意 SSID 在 Kconfig 里，可用 menuconfig 修改）");
    return ESP_OK;
}

bool app_wifi_is_connected(void)
{
    if (s_events == NULL) {
        return false;
    }
    return (xEventGroupGetBits(s_events) & WIFI_CONNECTED_BIT) != 0;
}

bool app_wifi_wait_connected(uint32_t timeout_ms)
{
    if (s_events == NULL) {
        return false;
    }
    EventBits_t bits = xEventGroupWaitBits(s_events, WIFI_CONNECTED_BIT, pdFALSE, pdTRUE,
                                          pdMS_TO_TICKS(timeout_ms));
    return (bits & WIFI_CONNECTED_BIT) != 0;
}

void app_wifi_disconnect(void)
{
    if (s_started) {
        esp_wifi_disconnect();
    }
}
