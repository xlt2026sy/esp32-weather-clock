/*
 * ============================================================================
 * BLE HID 键盘 —— 键值/报告逻辑层（与蓝牙无关，方便单独审阅）
 * ----------------------------------------------------------------------------
 * 分两层：
 *   - 本文件：ASCII→HID 映射、4x4 键盘三层映射表、按下帧/释放帧的组装与限速日志；
 *   - hid_kb_ble.c：NimBLE + esp_hid device 的传输层（GATT 由 esp_hid 建，不手写）。
 * ----------------------------------------------------------------------------
 * 报告格式（标准 boot keyboard，8 字节，与 hid_kb_ble.c 的报告描述符一致）：
 *   byte 0 : 修饰键位图（HID_KB_MOD_*，bit0..7 = LCtrl LShift LAlt LGUI
 *            RCtrl RShift RAlt RGUI）
 *   byte 1 : 保留，固定 0
 *   byte 2..7 : 6 个同时按下的 keycode（本轮只按 1 个，其余补 0）
 * 一次按键 = 两帧：先发"按下帧"（含 keycode），隔 8ms 再发"全零帧"（释放）。
 * 长按自动重复本轮没做（主机侧一般自带 key repeat，够用）。
 * ============================================================================
 */
#include "hid_kb.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_log.h"
#include "esp_timer.h"

#include "board_config.h"
#include "hid_kb_internal.h"

static const char *TAG = "hid_kb";

#define HID_KB_FRAME_GAP_MS     8     /* 按下帧与释放帧之间的间隔 */
#define HID_KB_CHAR_GAP_MS      8     /* 连续两个字符之间的间隔 */
#define HID_KB_LOG_INTERVAL_MS  5000  /* 同类告警的最小打印间隔（限速，防刷屏） */

typedef struct {
    uint8_t modifier;
    uint8_t keycode;
} hid_kb_key_t;

/* 4x4 矩阵键盘的物理布局（与 keypad.c 的 s_keymap 一致；换键帽只改这里与那里） */
static const char s_kp_layout[BOARD_KEYPAD_ROWS][BOARD_KEYPAD_COLS] = {
    { '1', '2', '3', 'A' },
    { '4', '5', '6', 'B' },
    { '7', '8', '9', 'C' },
    { '*', '0', '#', 'D' },
};

/*
 * 三层映射表（全部用 US 布局的 USB HID usage 0x07）：
 *   D 键 = 切层键（不产生 HID 输出）：数字层 → 符号/方向层 → 字母层 → 回到数字层
 *
 * 层 0「数字层」（掉电默认）：最常用的数字 + 编辑键
 *   +---+---+---+---------+
 *   | 1 | 2 | 3 |  Enter  |
 *   | 4 | 5 | 6 | Backspc |
 *   | 7 | 8 | 9 |   Tab   |
 *   |Esc| 0 |Spc| D=切层  |
 *   +---+---+---+---------+
 *
 * 层 1「符号/方向层」：方向键 + 本轮冻结的常用符号 . , - _ / : @
 *   +----+----+----+-------+
 *   | ↑  | ↓  | ←  |   .   |
 *   | →  | ,  | -  |   _   |
 *   | /  | :  | @  | Space |
 *   |Tab |Ent |Bksp| D=切层|
 *   +----+----+----+-------+
 *
 * 层 2「字母层」：16 个键 × 2 页，但每页只能装 15 个字母，所以 D 这一个键兼导航
 *   打字母的 15 个键按固定顺序： 1 2 3 4 5 6 7 8 9 * 0 # A B C
 *   第 0 页 = a..o，第 1 页 = p..z；D = 翻页（第 1 页再按回到数字/编辑层）
 *   （字母层里只剩 D 不产生 HID 输出；第 1 页末尾 4 个槽位是空的，丢弃）
 */
static const hid_kb_key_t s_layer_num[BOARD_KEYPAD_ROWS][BOARD_KEYPAD_COLS] = {
    { { 0, 0x1E }, { 0, 0x1F }, { 0, 0x20 }, { 0, HID_KB_KEY_ENTER } },
    { { 0, 0x21 }, { 0, 0x22 }, { 0, 0x23 }, { 0, HID_KB_KEY_BACKSPACE } },
    { { 0, 0x24 }, { 0, 0x25 }, { 0, 0x26 }, { 0, HID_KB_KEY_TAB } },
    { { 0, HID_KB_KEY_ESC }, { 0, 0x27 }, { 0, HID_KB_KEY_SPACE }, { 0, 0 } },
};

static const hid_kb_key_t s_layer_sym[BOARD_KEYPAD_ROWS][BOARD_KEYPAD_COLS] = {
    { { 0, HID_KB_KEY_UP }, { 0, HID_KB_KEY_DOWN }, { 0, HID_KB_KEY_LEFT }, { 0, 0x37 } },
    { { 0, HID_KB_KEY_RIGHT }, { 0, 0x36 }, { 0, 0x2D }, { HID_KB_MOD_LEFT_SHIFT, 0x2D } },
    { { 0, 0x38 }, { HID_KB_MOD_LEFT_SHIFT, 0x33 }, { HID_KB_MOD_LEFT_SHIFT, 0x1F },
      { 0, HID_KB_KEY_SPACE } },
    { { 0, HID_KB_KEY_TAB }, { 0, HID_KB_KEY_ENTER }, { 0, HID_KB_KEY_BACKSPACE }, { 0, 0 } },
};

/* 字母层：16 个键里 15 个打字母（1 2 3 4 5 6 7 8 9 * 0 # 加 A B C），只剩 D 一个键导航。
 * 为什么只留 D：14 个字母键 × 2 页只有 28 个槽，而 26 个字母 + 每多一个导航键就少一格，
 * 只要出现两个导航键，就必然有字母打不出来（13 键 × 2 页 = 26 刚好、零余量）。
 * D 在字母层做"翻页"（第 1 页 → 切回数字/编辑层，即 A→B→A 两页循环），在数字/符号层仍是切层。
 * 15 槽 × 2 页 = 30 个槽位，a..z 用掉 26 个，第 1 页末尾 4 格是空槽（丢弃，不发明新字符）。
 * 注意：这串是"键盘按键的先后顺序（= 槽位号）"，与 BLE 配对口令毫无关系（口令在 Kconfig 里）。 */
static const char s_alpha_keys[] = "1234567890*#ABC";
#define HID_KB_ALPHA_SLOTS      15    /* 每页字母槽位数 = 12 个数字/符号键 + 'A' 'B' 'C' */
#define HID_KB_ALPHA_PAGES      2

enum {
    HID_KB_LAYER_NUM = 0,
    HID_KB_LAYER_SYM = 1,
    HID_KB_LAYER_ALPHA = 2,
    HID_KB_LAYER_COUNT = 3,
};

static bool s_ready;                 /* 协议栈已起来（不代表主机已连上） */
static uint8_t s_layer = HID_KB_LAYER_NUM;
static uint8_t s_alpha_page;
static int64_t s_last_drop_log_ms;
static uint32_t s_dropped;

static const char *layer_name(uint8_t layer);

/* 层/页状态变化时打印一次（D 键在两个角色之间切换时调用）：
 *   数字/编辑层、符号/方向层 → 报层名；
 *   字母层 → 报页号与该页实际能打出的字母区间（第 1 页末尾有空槽，不能靠算术外推）。 */
static void log_layer_state(void)
{
    if (s_layer != HID_KB_LAYER_ALPHA) {
        ESP_LOGI(TAG, "键盘层 → %u（%s）", (unsigned)s_layer, layer_name(s_layer));
        return;
    }
    int base = (int)s_alpha_page * HID_KB_ALPHA_SLOTS;
    int first = base;
    int last = base;
    for (int i = 0; i < HID_KB_ALPHA_SLOTS; i++) {
        int idx = base + i;
        if (idx < 26) {
            last = idx;
        }
    }
    if (first >= 26) {
        ESP_LOGI(TAG, "键盘层 → 字母层第 %u 页（空页，按 D 回到数字/编辑）", (unsigned)s_alpha_page);
        return;
    }
    ESP_LOGI(TAG, "键盘层 → 字母层第 %u 页（%c..%c，%d 个字母；再按 D 换页/回数字层）",
             (unsigned)s_alpha_page, (char)('a' + first), (char)('a' + last), last - first + 1);
}

static const char *layer_name(uint8_t layer)
{
    switch (layer) {
    case HID_KB_LAYER_NUM: return "数字/编辑";
    case HID_KB_LAYER_SYM: return "符号/方向";
    case HID_KB_LAYER_ALPHA: return "字母";
    default: return "未知";
    }
}

/* 未连接/未就绪时丢弃按键：计数 + 限速打印（不阻塞、不刷屏） */
static void log_dropped_key(uint8_t modifier, uint8_t keycode)
{
    s_dropped++;
    int64_t now_ms = esp_timer_get_time() / 1000;
    if (now_ms - s_last_drop_log_ms < HID_KB_LOG_INTERVAL_MS) {
        return;
    }
    s_last_drop_log_ms = now_ms;
    ESP_LOGW(TAG, "HID 未就绪，丢弃按键（mod=0x%02x key=0x%02x），累计丢弃 %lu 次；"
                  "%d 秒内不再重复打印",
             modifier, keycode, (unsigned long)s_dropped, HID_KB_LOG_INTERVAL_MS / 1000);
}

/* 在 4x4 布局里找某个字符的 (行,列)；找不到返回 false */
static bool layout_lookup(char key, int *out_row, int *out_col)
{
    for (int r = 0; r < BOARD_KEYPAD_ROWS; r++) {
        for (int c = 0; c < BOARD_KEYPAD_COLS; c++) {
            if (s_kp_layout[r][c] == key) {
                *out_row = r;
                *out_col = c;
                return true;
            }
        }
    }
    return false;
}

/* ------------------------------------------------------------------------- */
/* 对外接口                                                                   */
/* ------------------------------------------------------------------------- */

esp_err_t hid_kb_init(void)
{
    s_ready = false;
    s_layer = HID_KB_LAYER_NUM;
    s_alpha_page = 0;
    s_dropped = 0;
    s_last_drop_log_ms = 0;

    esp_err_t err = hid_kb_ble_start();
    if (err != ESP_OK) {
        /* 蓝牙起不来不致命：物件仍然要能当钟用（见 AGENTS.md ①） */
        ESP_LOGE(TAG, "BLE HID 键盘启动失败：%s（键盘功能禁用，对时/显示不受影响）",
                 esp_err_to_name(err));
        return err;
    }
    s_ready = true;
    ESP_LOGI(TAG, "BLE HID 键盘已启用：设备名 \"%s\"，4x4 键盘三层映射（按 'D' 切层）",
             HID_KB_DEVICE_NAME);
    return ESP_OK;
}

esp_err_t hid_kb_deinit(void)
{
    esp_err_t err = hid_kb_ble_stop();
    s_ready = false;
    return err;
}

bool hid_kb_is_connected(void)
{
    /* 协议栈没起来（s_ready=false）时恒为 false：调用方据此回退本机模式，
     * 不会因为蓝牙起不来把整机功能拖死。 */
    return s_ready && hid_kb_ble_connected();
}

bool hid_kb_is_ready(void)
{
    return hid_kb_is_connected();
}

esp_err_t hid_kb_send_key(uint8_t modifier, uint8_t keycode)
{
    if (!s_ready || !hid_kb_ble_connected()) {
        log_dropped_key(modifier, keycode);
        return ESP_ERR_INVALID_STATE;
    }

    /* 按下帧：byte0=修饰键，byte1=保留 0，byte2=keycode，其余 0 */
    uint8_t press[HID_KB_REPORT_LEN] = { modifier, 0, keycode, 0, 0, 0, 0, 0 };
    esp_err_t err = hid_kb_ble_send_report(press);
    if (err != ESP_OK) {
        ESP_LOGD(TAG, "按下帧发送失败：%s", esp_err_to_name(err));
        return err;
    }

    /* 两帧之间必须留间隔：主机若在两帧之间没收到释放帧，会把两次按键合并 */
    vTaskDelay(pdMS_TO_TICKS(HID_KB_FRAME_GAP_MS));

    uint8_t release[HID_KB_REPORT_LEN] = { 0 };
    err = hid_kb_ble_send_report(release);
    if (err != ESP_OK) {
        ESP_LOGD(TAG, "释放帧发送失败：%s（主机侧按键可能卡住）", esp_err_to_name(err));
    }
    return err;
}

esp_err_t hid_kb_send_keypad_key(char key)
{
    /* D 键是唯一的导航键，本身永远不发 HID 报告：
     *   数字/编辑层、符号/方向层 → 切到下一层（进字母层时从第 0 页开始）；
     *   字母层 → 翻页；第 1 页再按 → 回到数字/编辑层（两页循环，不需要第三个键）。 */
    if (key == 'D') {
        if (s_layer == HID_KB_LAYER_ALPHA) {
            s_alpha_page = (uint8_t)((s_alpha_page + 1) % HID_KB_ALPHA_PAGES);
            if (s_alpha_page == 0) {
                s_layer = HID_KB_LAYER_NUM;
            }
        } else {
            s_layer = (uint8_t)((s_layer + 1) % HID_KB_LAYER_COUNT);
            if (s_layer == HID_KB_LAYER_ALPHA) {
                s_alpha_page = 0;
            }
        }
        log_layer_state();
        return ESP_OK;
    }

    if (!s_ready) {
        log_dropped_key(0, 0);
        return ESP_ERR_INVALID_STATE;
    }

    if (s_layer == HID_KB_LAYER_ALPHA) {
        /* 字母槽位 = s_alpha_keys 的下标（D 已在上面的分支返回，不在这里） */
        const char *pos = strchr(s_alpha_keys, key);
        if (pos == NULL) {
            ESP_LOGW(TAG, "字母层不认识按键 '%c'", key);
            return ESP_ERR_NOT_FOUND;
        }
        int letter_index = (int)s_alpha_page * HID_KB_ALPHA_SLOTS + (int)(pos - s_alpha_keys);
        if (letter_index >= 26) {
            return ESP_ERR_NOT_FOUND; /* 第 1 页末尾 4 个空槽：丢弃，不发明字符 */
        }
        return hid_kb_send_char((char)('a' + letter_index));
    }

    int row = 0;
    int col = 0;
    if (!layout_lookup(key, &row, &col)) {
        ESP_LOGW(TAG, "按键 '%c' 不在 4x4 布局里", key);
        return ESP_ERR_NOT_FOUND;
    }

    const hid_kb_key_t *k = (s_layer == HID_KB_LAYER_SYM) ? &s_layer_sym[row][col]
                                                          : &s_layer_num[row][col];
    return hid_kb_send_key(k->modifier, k->keycode);
}

/* ASCII → USB HID Usage ID（Keyboard/Keypad page 0x07），覆盖可打印 ASCII 与常用控制键 */
esp_err_t hid_kb_lookup_ascii(char c, uint8_t *out_keycode, uint8_t *out_modifier)
{
    if (out_keycode == NULL || out_modifier == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    *out_modifier = 0;

    if (c >= 'a' && c <= 'z') {
        *out_keycode = (uint8_t)(0x04 + (c - 'a'));
        return ESP_OK;
    }
    if (c >= 'A' && c <= 'Z') {
        *out_keycode = (uint8_t)(0x04 + (c - 'A'));
        *out_modifier = HID_KB_MOD_LEFT_SHIFT;
        return ESP_OK;
    }
    if (c >= '1' && c <= '9') {
        *out_keycode = (uint8_t)(0x1E + (c - '1'));
        return ESP_OK;
    }
    switch (c) {
    case '0': *out_keycode = 0x27; return ESP_OK;
    case '\n':
    case '\r': *out_keycode = HID_KB_KEY_ENTER; return ESP_OK;
    case '\t': *out_keycode = HID_KB_KEY_TAB; return ESP_OK;
    case ' ': *out_keycode = HID_KB_KEY_SPACE; return ESP_OK;
    case '-': *out_keycode = 0x2D; return ESP_OK;
    case '=': *out_keycode = 0x2E; return ESP_OK;
    case '[': *out_keycode = 0x2F; return ESP_OK;
    case ']': *out_keycode = 0x30; return ESP_OK;
    case '\\': *out_keycode = 0x31; return ESP_OK;
    case ';': *out_keycode = 0x33; return ESP_OK;
    case '\'': *out_keycode = 0x34; return ESP_OK;
    case '`': *out_keycode = 0x35; return ESP_OK;
    case ',': *out_keycode = 0x36; return ESP_OK;
    case '.': *out_keycode = 0x37; return ESP_OK;
    case '/': *out_keycode = 0x38; return ESP_OK;
    case '!': *out_keycode = 0x1E; *out_modifier = HID_KB_MOD_LEFT_SHIFT; return ESP_OK;
    case '@': *out_keycode = 0x1F; *out_modifier = HID_KB_MOD_LEFT_SHIFT; return ESP_OK;
    case '#': *out_keycode = 0x20; *out_modifier = HID_KB_MOD_LEFT_SHIFT; return ESP_OK;
    case '$': *out_keycode = 0x21; *out_modifier = HID_KB_MOD_LEFT_SHIFT; return ESP_OK;
    case '%': *out_keycode = 0x22; *out_modifier = HID_KB_MOD_LEFT_SHIFT; return ESP_OK;
    case '^': *out_keycode = 0x23; *out_modifier = HID_KB_MOD_LEFT_SHIFT; return ESP_OK;
    case '&': *out_keycode = 0x24; *out_modifier = HID_KB_MOD_LEFT_SHIFT; return ESP_OK;
    case '*': *out_keycode = 0x25; *out_modifier = HID_KB_MOD_LEFT_SHIFT; return ESP_OK;
    case '(': *out_keycode = 0x26; *out_modifier = HID_KB_MOD_LEFT_SHIFT; return ESP_OK;
    case ')': *out_keycode = 0x27; *out_modifier = HID_KB_MOD_LEFT_SHIFT; return ESP_OK;
    case '_': *out_keycode = 0x2D; *out_modifier = HID_KB_MOD_LEFT_SHIFT; return ESP_OK;
    case '+': *out_keycode = 0x2E; *out_modifier = HID_KB_MOD_LEFT_SHIFT; return ESP_OK;
    case ':': *out_keycode = 0x33; *out_modifier = HID_KB_MOD_LEFT_SHIFT; return ESP_OK;
    case '"': *out_keycode = 0x34; *out_modifier = HID_KB_MOD_LEFT_SHIFT; return ESP_OK;
    default: return ESP_ERR_NOT_FOUND;
    }
}

esp_err_t hid_kb_send_char(char c)
{
    uint8_t keycode = 0;
    uint8_t modifier = 0;
    esp_err_t err = hid_kb_lookup_ascii(c, &keycode, &modifier);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "字符 0x%02x 无法映射到 HID usage", (unsigned char)c);
        return err;
    }
    /* 按下帧 + 释放帧都在 hid_kb_send_key 里完成 */
    err = hid_kb_send_key(modifier, keycode);
    if (err == ESP_OK) {
        vTaskDelay(pdMS_TO_TICKS(HID_KB_CHAR_GAP_MS));
    }
    return err;
}

esp_err_t hid_kb_send_string(const char *s)
{
    if (s == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t first_err = ESP_OK;
    for (const char *p = s; *p != '\0'; p++) {
        esp_err_t err = hid_kb_send_char(*p);
        if (err != ESP_OK && first_err == ESP_OK) {
            first_err = err;
        }
    }
    return first_err;
}
