/*
 * keypad_gpio.c —— 4x4 矩阵键盘的真实扫描后端（行输出 / 列输入上拉）
 * ----------------------------------------------------------------------------
 * 扫描方式：每次只把一行拉低，其余行拉高，读 4 列；某列为低 = 该行该列交叉点闭合。
 * 4 行 × 50us 建立时间 = 每轮约 200us，扫描周期 20ms 由 keypad.c 控制。
 *
 * 返回语义（与 keypad.h 约定一致）：
 *   true  = 本轮扫描执行了（rows[] 为当前矩阵状态，可能全 0）
 *   false = 后端不可用（未初始化 / GPIO 配置失败）
 * 注意：keypad.c 只在返回 true 时更新消抖状态，所以"无键按下"也必须返回 true，
 * 否则松开事件永远采不到，同一个键第二次按会不上报。
 *
 * 引脚全部来自 board_config.h（待实物核对）：ROW0..3=GPIO4/5/6/7，COL0..3=GPIO15/16/17/18。
 * 实物若自带编码芯片（PCF8574 等），本后端不适用，见 docs/pinmap.md 上电前检查清单。
 */
#include "keypad.h"

#include <stdbool.h>
#include <stdint.h>

#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_rom_sys.h"

#include "board_config.h"

static const char *TAG = "keypad_gpio";

static const int s_rows[BOARD_KEYPAD_ROWS] = {
    BOARD_KEYPAD_ROW0, BOARD_KEYPAD_ROW1, BOARD_KEYPAD_ROW2, BOARD_KEYPAD_ROW3,
};

static const int s_cols[BOARD_KEYPAD_COLS] = {
    BOARD_KEYPAD_COL0, BOARD_KEYPAD_COL1, BOARD_KEYPAD_COL2, BOARD_KEYPAD_COL3,
};

static bool s_ready;

static void rows_set_all(int level)
{
    for (int i = 0; i < BOARD_KEYPAD_ROWS; i++) {
        (void)gpio_set_level(s_rows[i], level);
    }
}

esp_err_t keypad_backend_init(void)
{
    uint64_t out_mask = 0;
    uint64_t in_mask = 0;
    for (int i = 0; i < BOARD_KEYPAD_ROWS; i++) {
        out_mask |= (1ULL << (unsigned)s_rows[i]);
    }
    for (int i = 0; i < BOARD_KEYPAD_COLS; i++) {
        in_mask |= (1ULL << (unsigned)s_cols[i]);
    }

    gpio_config_t rows_cfg = {
        .pin_bit_mask = out_mask,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t err = gpio_config(&rows_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "配置行输出失败：%s", esp_err_to_name(err));
        return err;
    }

    gpio_config_t cols_cfg = {
        .pin_bit_mask = in_mask,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    err = gpio_config(&cols_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "配置列输入失败：%s", esp_err_to_name(err));
        return err;
    }

    /* 未选中时所有行保持高电平，列靠内部上拉拉高 */
    rows_set_all(1);

    s_ready = true;
    ESP_LOGI(TAG, "扫描后端就绪：行 GPIO%d/%d/%d/%d（输出） 列 GPIO%d/%d/%d/%d（输入上拉）",
             s_rows[0], s_rows[1], s_rows[2], s_rows[3],
             s_cols[0], s_cols[1], s_cols[2], s_cols[3]);
    return ESP_OK;
}

bool keypad_backend_scan(uint8_t rows[BOARD_KEYPAD_ROWS])
{
    if (rows == NULL) {
        return false;
    }
    if (!s_ready) {
        for (int i = 0; i < BOARD_KEYPAD_ROWS; i++) {
            rows[i] = 0;
        }
        return false;
    }

    for (int r = 0; r < BOARD_KEYPAD_ROWS; r++) {
        /* 只拉低当前行，其余行拉高：交叉点闭合时，低电平只会灌到本行的列上 */
        for (int i = 0; i < BOARD_KEYPAD_ROWS; i++) {
            (void)gpio_set_level(s_rows[i], (i == r) ? 0 : 1);
        }
        esp_rom_delay_us(50); /* 给列线上拉留建立时间（薄膜键盘 50us 足够） */

        uint8_t bits = 0;
        for (int c = 0; c < BOARD_KEYPAD_COLS; c++) {
            if (gpio_get_level(s_cols[c]) == 0) {
                bits |= (uint8_t)(1u << c);
            }
        }
        rows[r] = bits;
    }

    rows_set_all(1);
    return true;
}
