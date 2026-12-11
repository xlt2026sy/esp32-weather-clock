#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

/* 一屏时钟快照 */
typedef struct {
    int hour;
    int minute;
    int second;
    bool synced;          /* 是否已对时（未对时显示 "--:--"） */
    const char *source;   /* "http-aliyun" / "sntp"（仅 SNTP）/ "sntp-fallback"（HTTP 失败回落）/ "none" */
} display_clock_t;

/* 一屏天气快照 */
typedef struct {
    bool valid;
    const char *city;
    const char *text;
    int temperature;
} display_weather_t;

esp_err_t display_init(void);

/* 业务侧唯一入口：UI 只在文本层工作，7 段点阵编解码由后端负责 */
void display_show_clock(const display_clock_t *clock);
void display_show_weather(const display_weather_t *weather);
void display_show_message(const char *line0, const char *line1);

/* 清屏（等价于 stop） */
void display_clear(void);

/* --------------------------- 后端（stub/驱动）实现 ---------------------------
 * 本轮后端是 display_stub.c：只往串口打格式化后的内容。
 * 后续接 MAX7219 时新增 display_max7219.c 实现这四个函数即可，
 * display.c 的格式化/去重/节流逻辑不用改。
 * 引脚见 board_config.h（BOARD_MAX7219_PIN_DIN/CLK/CS，待实物核对）。
 */
void display_backend_init(void);
void display_backend_render_clock(const char *seven_seg, const char *pretty, bool synced);
void display_backend_render_weather(const char *line);
void display_backend_render_message(const char *line0, const char *line1);
