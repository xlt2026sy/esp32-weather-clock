#include "display.h"

#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "esp_log.h"

static const char *TAG = "display";

static SemaphoreHandle_t s_lock;
static bool s_has_clock;
static int s_last_hhmm = -1;
static bool s_last_synced;
static char s_last_weather_line[96];

esp_err_t display_init(void)
{
    if (s_lock == NULL) {
        s_lock = xSemaphoreCreateMutex();
        if (s_lock == NULL) {
            ESP_LOGE(TAG, "创建 display 互斥锁失败");
            return ESP_ERR_NO_MEM;
        }
    }
    display_backend_init();
    ESP_LOGI(TAG, "显示子系统就绪（后端=stub，MAX7219 8 位 7 段待实物接入）");
    return ESP_OK;
}

/* 7 段后端要的是 4 位数字串；未对时用 "-" 表示熄灭位 */
static void format_seven_seg(const display_clock_t *c, char *out, size_t out_len)
{
    if (!c->synced) {
        snprintf(out, out_len, "--:--");
        return;
    }
    snprintf(out, out_len, "%02d%02d", c->hour % 100, c->minute % 100);
}

void display_show_clock(const display_clock_t *clock)
{
    if (clock == NULL || s_lock == NULL) {
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);

    int hhmm = clock->hour * 100 + clock->minute;
    bool changed = (!s_has_clock) || (hhmm != s_last_hhmm) || (clock->synced != s_last_synced);
    if (!changed) {
        xSemaphoreGive(s_lock);
        return;
    }

    char seg[8];
    char pretty[48];
    format_seven_seg(clock, seg, sizeof(seg));
    if (clock->synced) {
        snprintf(pretty, sizeof(pretty), "%02d:%02d:%02d", clock->hour, clock->minute, clock->second);
    } else {
        snprintf(pretty, sizeof(pretty), "--:--:-- (未对时)");
    }

    display_backend_render_clock(seg, pretty, clock->synced);

    s_has_clock = true;
    s_last_hhmm = hhmm;
    s_last_synced = clock->synced;
    xSemaphoreGive(s_lock);
}

void display_show_weather(const display_weather_t *weather)
{
    if (weather == NULL || s_lock == NULL) {
        return;
    }
    char line[96];
    if (!weather->valid) {
        snprintf(line, sizeof(line), "天气: 无数据（离线）");
    } else {
        snprintf(line, sizeof(line), "%s %s %d°C",
                 weather->city ? weather->city : "?",
                 weather->text ? weather->text : "?",
                 weather->temperature);
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (strcmp(line, s_last_weather_line) == 0) {
        xSemaphoreGive(s_lock);
        return;
    }
    display_backend_render_weather(line);
    strlcpy(s_last_weather_line, line, sizeof(s_last_weather_line));
    xSemaphoreGive(s_lock);
}

void display_show_message(const char *line0, const char *line1)
{
    if (s_lock == NULL) {
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    display_backend_render_message(line0 ? line0 : "", line1 ? line1 : "");
    /* 消息顶掉了时钟画面：把去重状态清掉，下一次 push_clock_to_display()
     * 才会真正重绘时钟，而不是被 hhmm 未变挡住（最多停留 1 秒）。 */
    s_last_hhmm = -1;
    s_has_clock = false;
    xSemaphoreGive(s_lock);
}

void display_clear(void)
{
    if (s_lock == NULL) {
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_has_clock = false;
    s_last_hhmm = -1;
    s_last_weather_line[0] = '\0';
    display_backend_render_message("", "");
    xSemaphoreGive(s_lock);
}
