#include "keypad.h"

#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "esp_log.h"

#include "board_config.h"

static const char *TAG = "keypad";

#define KEYPAD_QUEUE_LEN      16
#define KEYPAD_DEBOUNCE_SCANS 3   /* 连续 3 次读到同一状态才算稳定（20ms × 3 = 60ms） */

/* 4x4 键盘标准布局（行列顺序待实物核对，只改这张表） */
static const char s_keymap[BOARD_KEYPAD_ROWS][BOARD_KEYPAD_COLS] = {
    { '1', '2', '3', 'A' },
    { '4', '5', '6', 'B' },
    { '7', '8', '9', 'C' },
    { '*', '0', '#', 'D' },
};

static QueueHandle_t s_queue;
static volatile uint32_t s_event_count;
static bool s_backend_ok;

static void keypad_scan_task(void *arg)
{
    (void)arg;
    uint8_t prev[4] = { 0 };
    uint8_t stable[4] = { 0 };
    uint8_t same_count[4][4];
    memset(same_count, 0, sizeof(same_count));

    for (;;) {
        uint8_t rows[4] = { 0 };
        if (keypad_backend_scan(rows)) {
            for (int r = 0; r < BOARD_KEYPAD_ROWS; r++) {
                for (int c = 0; c < BOARD_KEYPAD_COLS; c++) {
                    bool pressed = (rows[r] >> c) & 0x01;
                    bool was = (prev[r] >> c) & 0x01;
                    if (pressed == was) {
                        same_count[r][c]++;
                    } else {
                        same_count[r][c] = 0;
                    }
                    if (same_count[r][c] >= KEYPAD_DEBOUNCE_SCANS) {
                        bool stable_pressed = (stable[r] >> c) & 0x01;
                        if (pressed && !stable_pressed) {
                            stable[r] |= (uint8_t)(1u << c);
                            keypad_event_t ev = {
                                .row = (uint8_t)r,
                                .col = (uint8_t)c,
                                .key = s_keymap[r][c],
                            };
                            if (xQueueSend(s_queue, &ev, 0) == pdTRUE) {
                                s_event_count++;
                                ESP_LOGI(TAG, "按键 (row=%d,col=%d) -> '%c'", r, c, ev.key);
                            } else {
                                ESP_LOGW(TAG, "按键队列满，丢弃 (row=%d,col=%d)", r, c);
                            }
                        } else if (!pressed && stable_pressed) {
                            stable[r] &= (uint8_t)~(1u << c);
                        }
                    }
                    if (pressed) {
                        prev[r] |= (uint8_t)(1u << c);
                    } else {
                        prev[r] &= (uint8_t)~(1u << c);
                    }
                }
            }
        }
        vTaskDelay(pdMS_TO_TICKS(BOARD_KEYPAD_SCAN_PERIOD_MS));
    }
}

esp_err_t keypad_init(void)
{
    if (s_queue != NULL) {
        return ESP_OK;
    }
    s_queue = xQueueCreate(KEYPAD_QUEUE_LEN, sizeof(keypad_event_t));
    if (s_queue == NULL) {
        ESP_LOGE(TAG, "创建按键队列失败");
        return ESP_ERR_NO_MEM;
    }

    esp_err_t err = keypad_backend_init();
    s_backend_ok = (err == ESP_OK);
    if (!s_backend_ok) {
        ESP_LOGW(TAG, "键盘后端初始化失败：%s（扫描任务仍会启动，只是读不到按键）", esp_err_to_name(err));
    }

    BaseType_t ok = xTaskCreate(keypad_scan_task, "keypad_scan", 3072, NULL, 3, NULL);
    if (ok != pdPASS) {
        ESP_LOGE(TAG, "创建键盘扫描任务失败");
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "键盘子系统就绪：%dx%d 矩阵，扫描周期 %d ms，消抖 %d 次",
             BOARD_KEYPAD_ROWS, BOARD_KEYPAD_COLS, BOARD_KEYPAD_SCAN_PERIOD_MS, KEYPAD_DEBOUNCE_SCANS);
    return ESP_OK;
}

bool keypad_poll(keypad_event_t *out)
{
    if (out == NULL || s_queue == NULL) {
        return false;
    }
    return xQueueReceive(s_queue, out, 0) == pdTRUE;
}

uint32_t keypad_pending(void)
{
    if (s_queue == NULL) {
        return 0;
    }
    return (uint32_t)uxQueueMessagesWaiting(s_queue);
}

uint32_t keypad_event_count(void)
{
    return s_event_count;
}
