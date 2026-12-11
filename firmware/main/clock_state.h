#pragma once

#include <stdbool.h>
#include <stdint.h>

/* 时间源类型（避免 clock_state 反向依赖 time_source） */
typedef enum {
    CLOCK_SRC_NONE = 0,
    CLOCK_SRC_HTTP,          /* 契约 A：阿里云时间接口 */
    CLOCK_SRC_SNTP_PRIMARY,  /* SNTP 是唯一对时路径（没配 HTTP 时间源）→ 名字 "sntp" */
    CLOCK_SRC_SNTP,          /* HTTP 失败后的兜底 SNTP → 名字 "sntp-fallback" */
} clock_state_source_t;

void clock_state_init(void);

/* 同步成功后调用：记录基准时刻与单调时钟读数 */
void clock_state_set_synced(int64_t unix_ms, clock_state_source_t src);

/* 当前 UNIX 毫秒（基于 time()/settimeofday 基准 + 单调时钟外推）；未同步返回 0 */
int64_t clock_state_get_unix_ms(void);

bool clock_state_is_synced(void);
int64_t clock_state_last_sync_unix_ms(void);
clock_state_source_t clock_state_source(void);
const char *clock_state_source_name(void);
const char *clock_state_source_name_of(clock_state_source_t src);
