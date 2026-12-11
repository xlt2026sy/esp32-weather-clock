#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

/* 一次按键事件：行/列 + 映射后的字符 */
typedef struct {
    uint8_t row;    /* 0..3 */
    uint8_t col;    /* 0..3 */
    char key;       /* '0'..'9' 'A'..'D' '*' '#' */
} keypad_event_t;

esp_err_t keypad_init(void);

/* 非阻塞取一个事件；有事件返回 true */
bool keypad_poll(keypad_event_t *out);

/* 队列里当前的待处理事件数 */
uint32_t keypad_pending(void);

/* 事件总数（自启动以来，调试用） */
uint32_t keypad_event_count(void);

/* --------------------------- 后端（驱动）实现 ---------------------------
 * 当前后端是 keypad_gpio.c：行输出拉低、列输入上拉，真实 GPIO 扫描
 * （实物引脚待按 docs/pinmap.md 核对）。keypad_stub.c 保留作无硬件占位，已不参与编译。
 * 换后端只需实现下面两个函数，扫描任务/消抖/队列/键位映射（keypad.c）不用改。
 */
esp_err_t keypad_backend_init(void);
/* 扫一轮整张矩阵：rows[i] 的第 j 位表示 (i, j) 是否按下；
 * 返回 false 表示后端不可用（未初始化），true 表示本轮采集有效（可能全 0）。 */
bool keypad_backend_scan(uint8_t rows[4]);
