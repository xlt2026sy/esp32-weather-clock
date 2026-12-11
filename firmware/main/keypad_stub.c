/*
 * keypad_stub.c —— 键盘后端 stub（本轮唯一允许的"假实现"之一）
 *
 * 为什么本轮不做真扫描：
 *   1) 4x4 薄膜键盘未到货，行列引脚全部"待实物核对"；
 *   2) 扫描逻辑（20ms 周期 + 3 次消抖 + 队列投递）已经在 keypad.c 里实现，
 *      后端只要提供"读到一行电平"即可，换成真 GPIO 不牵动上层；
 *   3) 本 stub 明确返回 false（读不到矩阵），不会伪造按键事件。
 *
 * 后续接真驱动的落点：
 *   - 新增 keypad_gpio.c：ROW0..3（GPIO4/5/6/7）配成输出，逐行拉低；
 *     COL0..3（GPIO15/16/17/18）配成 gpio_pullup 输入，读低电平表示按下；
 *   - 用 esp_driver_gpio 的 gpio_config() + gpio_set_level()/gpio_get_level()，
 *     打印时为每个引脚配一个 ESP_LOGI，先在 V4 人工项里核对行列顺序；
 *   - 在 firmware/main/CMakeLists.txt 里把本文件换成 keypad_gpio.c。
 */
#include "keypad.h"

#include "esp_log.h"

#include "board_config.h"

static const char *TAG = "keypad_stub";

esp_err_t keypad_backend_init(void)
{
    ESP_LOGI(TAG, "后端 stub 初始化：ROW0..3=GPIO%d/%d/%d/%d COL0..3=GPIO%d/%d/%d/%d（待实物核对）",
             BOARD_KEYPAD_ROW0, BOARD_KEYPAD_ROW1, BOARD_KEYPAD_ROW2, BOARD_KEYPAD_ROW3,
             BOARD_KEYPAD_COL0, BOARD_KEYPAD_COL1, BOARD_KEYPAD_COL2, BOARD_KEYPAD_COL3);
    ESP_LOGI(TAG, "未配置 GPIO，扫描恒为空矩阵：不产生假按键事件");
    /* 返回 ESP_OK：后端自身没问题，只是没有硬件可读 */
    return ESP_OK;
}

bool keypad_backend_scan(uint8_t rows[BOARD_KEYPAD_ROWS])
{
    for (int i = 0; i < BOARD_KEYPAD_ROWS; i++) {
        rows[i] = 0;
    }
    /* false = 本轮没有任何按下的键可上报 */
    return false;
}
