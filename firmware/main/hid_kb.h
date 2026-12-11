#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

/*
 * ============================================================================
 * BLE HID 键盘（设备角色：本机当键盘，PC/手机当主机）
 * ----------------------------------------------------------------------------
 * 实现状态（本轮）：
 *   - hid_kb_init / hid_kb_deinit / hid_kb_is_ready       真实现（NimBLE + esp_hid device）
 *   - hid_kb_send_key / send_char / send_string           真实现（按下帧 + 释放帧两帧）
 *   - hid_kb_lookup_ascii                                 真实现（US 布局 ASCII → HID usage）
 *   - hid_kb_send_keypad_key                              真实现（4x4 键盘三层映射）
 * 仍然会返回错误、但都是"真实原因"而不是桩：
 *   - ESP_ERR_INVALID_STATE：协议栈没起来，或主机还没连上（此时按键被丢弃，不阻塞）
 *   - ESP_ERR_NOT_FOUND    ：该字符/按键在本轮冻结的映射表里没有对应 HID usage
 *   - 其它                 ：底层 BLE 发送失败（例如主机刚断开），调用者重试即可
 * 未做：长按自动重复、组合键（Ctrl/Alt/GUI）由键盘层自己产生、多主机切换。
 * ============================================================================
 */

/* HID 修饰键位掩码（与 USB HID 键盘报告的第 0 字节一致） */
#define HID_KB_MOD_LEFT_CTRL   0x01
#define HID_KB_MOD_LEFT_SHIFT  0x02
#define HID_KB_MOD_LEFT_ALT    0x04
#define HID_KB_MOD_LEFT_GUI    0x08
#define HID_KB_MOD_RIGHT_CTRL  0x10
#define HID_KB_MOD_RIGHT_SHIFT 0x20
#define HID_KB_MOD_RIGHT_ALT   0x40
#define HID_KB_MOD_RIGHT_GUI   0x80

/* 常用非打印键的 USB HID Usage ID（Keyboard/Keypad page 0x07） */
#define HID_KB_KEY_ENTER       0x28
#define HID_KB_KEY_ESC         0x29
#define HID_KB_KEY_BACKSPACE   0x2A
#define HID_KB_KEY_TAB         0x2B
#define HID_KB_KEY_SPACE       0x2C
#define HID_KB_KEY_RIGHT       0x4F
#define HID_KB_KEY_LEFT        0x50
#define HID_KB_KEY_DOWN        0x51
#define HID_KB_KEY_UP          0x52

/* 建立 BLE HID 键盘并开始广播（不阻塞等待连接）。
 * 返回非 ESP_OK 表示蓝牙不可用：键盘功能禁用，对时/显示照常。 */
esp_err_t hid_kb_init(void);

/* 停止广播并注销 HID 设备（蓝牙控制器保持运行；之后不支持再次 init） */
esp_err_t hid_kb_deinit(void);

/* 主机（PC/手机）是否已连上 —— 输入仲裁用的唯一判据。
 * true  ：走键盘模式，按键用 hid_kb_send_keypad_key() 发到主机；
 * false ：走本机设置模式（未连接，或蓝牙协议栈压根没起来）。 */
bool hid_kb_is_connected(void);

/* 语义与 hid_kb_is_connected() 完全一致（ready = 协议栈就绪 && 主机已连接），
 * 保留旧名字只为兼容既有调用；新代码请用 hid_kb_is_connected()。 */
bool hid_kb_is_ready(void);

/* 发一个键：modifier 用 HID_KB_MOD_*，keycode 用 USB HID Usage ID。
 * 内部自动补"按下帧 → 释放帧"两帧；未连接时立即返回 ESP_ERR_INVALID_STATE。 */
esp_err_t hid_kb_send_key(uint8_t modifier, uint8_t keycode);

/* 4x4 矩阵键盘的一个键（'0'-'9' 'A'-'D' '*' '#'）→ HID 报告（每次按键 = 按下帧 + 松开帧）。
 * 三层映射（数字/编辑 → 符号/方向 → 字母两页），每层 16 个键全部有用：
 *   - 数字/符号层：15 键发报告 + 'D' 切层；
 *   - 字母层：15 键打字母 + 'D' 翻页（第 1 页再按 'D' 回数字/编辑层）。
 * 映射表与推导见 hid_kb.c 顶部注释、docs/ble-keyboard.md、docs/hid-principles.md。
 * 这是"真按键接入"后唯一需要接线的地方（main.c 的按键处理里调它）。 */
esp_err_t hid_kb_send_keypad_key(char key);

/* ASCII → USB HID Usage ID（Keyboard/Keypad page 0x07），可单独用于自测 */
esp_err_t hid_kb_lookup_ascii(char c, uint8_t *out_keycode, uint8_t *out_modifier);

/* 把 ASCII 字符翻译成 HID 报告并发送（含 shift 处理），一次按键两帧 */
esp_err_t hid_kb_send_char(char c);

/* 发送一个字符串（逐字符，每个字符间隔 8ms） */
esp_err_t hid_kb_send_string(const char *s);
