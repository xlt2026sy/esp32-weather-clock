#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

/*
 * ============================================================================
 * hid_kb 内部接口：hid_kb.c（键值/报告逻辑）←→ hid_kb_ble.c（BLE 传输层）
 * ----------------------------------------------------------------------------
 * 本文件不对外（main.c 只 include hid_kb.h）。分成两层的原因：
 *   - 键位映射、ASCII 表、按下/释放两帧的时序是纯逻辑，可以脱离蓝牙单独审阅；
 *   - 蓝牙/NimBLE/esp_hid 的样板代码集中在 hid_kb_ble.c，出问题时只需看一处。
 * ============================================================================
 */

/* 广播名：主机（PC/手机）蓝牙列表里看到的名字 */
#define HID_KB_DEVICE_NAME          "ESP32-WeatherClock-KB"

/* 标准 boot keyboard 输入报告长度：modifier + reserved + 6 个 keycode = 8 字节 */
#define HID_KB_REPORT_LEN           8

/* HID 输入报告的 Report ID（与 hid_kb_ble.c 里报告描述符中的 0x85 0x01 一致） */
#define HID_KB_REPORT_ID_INPUT      1

/*
 * 建立 BLE HID 键盘：BT 控制器 → NimBLE host → esp_hid device → 开始广播。
 * 返回 ESP_OK 表示协议栈已起来（不含"主机已连上"）；失败则键盘整体降级为不可用，
 * 其余子系统（对时/显示）不受影响。
 * 注意：本函数不阻塞等待连接，广播与连接都在后台任务/事件回调里推进。
 */
esp_err_t hid_kb_ble_start(void);

/* 停止广播并注销 HID 设备（BT 控制器与 NimBLE host 任务保持运行，见实现处注释） */
esp_err_t hid_kb_ble_stop(void);

/* 主机是否已连接（连接后才能真正发报告；未连接时发送直接返回错误） */
bool hid_kb_ble_connected(void);

/*
 * 发一份 8 字节 boot keyboard 输入报告（hid_kb.c 负责按下帧/释放帧的组装）。
 * 未连接返回 ESP_ERR_INVALID_STATE；发送失败返回底层错误。不阻塞、不重试。
 */
esp_err_t hid_kb_ble_send_report(const uint8_t report[HID_KB_REPORT_LEN]);
