#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

/* 时间源类型（与 clock_state 的枚举一一对应） */
typedef enum {
    TIME_SOURCE_NONE = 0,
    TIME_SOURCE_HTTP,
    TIME_SOURCE_SNTP,
} time_source_type_t;

/*
 * 单次对时：先按契约 A 打 HTTP（{base}/api/v1/time，3000ms 超时），
 * 失败自动回落 SNTP。本身会阻塞调用者（HTTP 2 次 + SNTP 最多 10 秒），
 * 因此**不要从 app_main 直接调用**——用 time_source_start_sync()。
 * 未联网时立即返回 ESP_ERR_INVALID_STATE（不等待）。
 * 返回 ESP_OK 表示至少一条路径成功；ESP_FAIL 表示全部失败（时钟保持未同步）。
 */
esp_err_t time_source_init(void);

/*
 * 启动常驻对时任务（不阻塞）：开机即可进主循环，
 * 联网后自动对时；未同步每 10 秒重试；已同步每 6 小时复核一次。
 * 返回 ESP_OK 表示任务已创建。
 */
esp_err_t time_source_start_sync(void);

/* 当前 UNIX 毫秒；未同步返回 0 */
int64_t time_source_get_unix_ms(void);

bool time_source_clock_is_valid(void);

time_source_type_t time_source_get_active(void);
const char *time_source_name(time_source_type_t t);

/* 设备 ID：16 位小写 hex（Kconfig 指定或由 MAC 派生） */
const char *time_source_device_id(void);
