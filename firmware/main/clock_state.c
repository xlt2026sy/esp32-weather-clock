#include "clock_state.h"

#include <string.h>

#include "esp_timer.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"

static const char *TAG = "clock_state";

/* esp_timer（微秒）与 pub 时刻均用同一把临界区保护，保证 64 位读写一致 */
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

static int64_t s_base_unix_ms = 0;      /* 同步时刻的 UNIX 毫秒 */
static int64_t s_base_mono_us = 0;      /* 同步时刻的 esp_timer 读数 */
static int64_t s_last_sync_unix_ms = 0;
static bool s_synced = false;
static clock_state_source_t s_source = CLOCK_SRC_NONE;

void clock_state_init(void)
{
    taskENTER_CRITICAL(&s_mux);
    s_base_unix_ms = 0;
    s_base_mono_us = 0;
    s_last_sync_unix_ms = 0;
    s_synced = false;
    s_source = CLOCK_SRC_NONE;
    taskEXIT_CRITICAL(&s_mux);
    ESP_LOGI(TAG, "走时模块初始化（等待首次对时）");
}

void clock_state_set_synced(int64_t unix_ms, clock_state_source_t src)
{
    if (unix_ms <= 0) {
        ESP_LOGE(TAG, "拒绝无效时间戳 %lld", (long long)unix_ms);
        return;
    }
    int64_t mono = esp_timer_get_time();
    taskENTER_CRITICAL(&s_mux);
    s_base_unix_ms = unix_ms;
    s_base_mono_us = mono;
    s_last_sync_unix_ms = unix_ms;
    s_synced = true;
    s_source = src;
    taskEXIT_CRITICAL(&s_mux);
    ESP_LOGI(TAG, "对时成功：unix_ms=%lld 源=%s", (long long)unix_ms, clock_state_source_name_of(src));
}

int64_t clock_state_get_unix_ms(void)
{
    bool synced;
    int64_t base_unix_ms;
    int64_t base_mono_us;
    taskENTER_CRITICAL(&s_mux);
    synced = s_synced;
    base_unix_ms = s_base_unix_ms;
    base_mono_us = s_base_mono_us;
    taskEXIT_CRITICAL(&s_mux);

    if (!synced) {
        return 0;
    }
    int64_t elapsed_us = esp_timer_get_time() - base_mono_us;
    if (elapsed_us < 0) {
        elapsed_us = 0;
    }
    return base_unix_ms + elapsed_us / 1000;
}

bool clock_state_is_synced(void)
{
    taskENTER_CRITICAL(&s_mux);
    bool synced = s_synced;
    taskEXIT_CRITICAL(&s_mux);
    return synced;
}

int64_t clock_state_last_sync_unix_ms(void)
{
    taskENTER_CRITICAL(&s_mux);
    int64_t v = s_last_sync_unix_ms;
    taskEXIT_CRITICAL(&s_mux);
    return v;
}

clock_state_source_t clock_state_source(void)
{
    taskENTER_CRITICAL(&s_mux);
    clock_state_source_t v = s_source;
    taskEXIT_CRITICAL(&s_mux);
    return v;
}

const char *clock_state_source_name_of(clock_state_source_t src)
{
    switch (src) {
    case CLOCK_SRC_HTTP:         return "http-aliyun";
    case CLOCK_SRC_SNTP_PRIMARY: return "sntp";          /* 唯一路径：不是兜底，别叫 fallback */
    case CLOCK_SRC_SNTP:         return "sntp-fallback"; /* HTTP 配了但失败，才叫兜底 */
    default:                     return "none";
    }
}

const char *clock_state_source_name(void)
{
    return clock_state_source_name_of(clock_state_source());
}
