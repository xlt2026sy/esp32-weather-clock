#pragma once

#include <stdbool.h>

#include "esp_err.h"

/* 心知天气 v3 weather/now.json → now 节点 */
typedef struct {
    bool valid;
    char city[32];
    char text[32];        /* 天气现象，如 "晴" */
    char code[8];         /* 现象代码，如 "0" */
    int  temperature;     /* 摄氏度 */
    char last_update[40];
} weather_now_t;

/* 心知天气 v3 life/suggestion.json → 三条生活指数（官方返回可能更多，只取三条） */
typedef struct {
    bool valid;
    char dressing_brief[64];
    char dressing_details[192];
    char sport_brief[64];
    char sport_details[192];
    char car_washing_brief[64];
    char car_washing_details[192];
    char last_update[40];
} weather_life_t;

esp_err_t weather_init(void);

/* 拉取 now + suggestion（阻塞，最长约 16 秒）；无 key 时装载内置 mock 且不发请求 */
esp_err_t weather_refresh(void);

/* 读取快照（内部加锁，可跨任务调用） */
void weather_get_now(weather_now_t *out);
void weather_get_life(weather_life_t *out);
bool weather_has_data(void);

/* 解析函数单独暴露，便于后续单测与 mock 校验 */
esp_err_t weather_parse_now(const char *json, weather_now_t *out);
esp_err_t weather_parse_life(const char *json, weather_life_t *out);
