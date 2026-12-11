#pragma once

/*
 * Kconfig 值封装：应用层只引用 APP_CFG_*，不直接碰 CONFIG_APP_*，
 * 便于后续改为运行时配置（NVS/串口命令）。
 */

/* ---- WiFi ---------------------------------------------------------------- */
#define APP_CFG_WIFI_SSID        CONFIG_APP_WIFI_SSID
#define APP_CFG_WIFI_PASSWORD    CONFIG_APP_WIFI_PASSWORD
#define APP_CFG_WIFI_MAX_BACKOFF_MS  (30 * 1000)

/* ---- 时间源（契约 A：阿里云时间接口） ------------------------------------ */
#define APP_CFG_TIME_BASE_URL    CONFIG_APP_TIME_BASE_URL
#define APP_CFG_DEVICE_ID        CONFIG_APP_DEVICE_ID
#define APP_CFG_DEVICE_KEY       CONFIG_APP_DEVICE_KEY
#define APP_CFG_TIME_HTTP_TIMEOUT_MS    3000   /* 契约：设备侧超时 3000ms */
#define APP_CFG_TIME_HTTP_MAX_ATTEMPTS  2
#define APP_CFG_TIME_SNTP_TIMEOUT_MS    10000
#define APP_CFG_TIME_RETRY_INTERVAL_MS  (30 * 1000)

/* ---- 天气（契约 B：心知天气 v3，官方契约不改） --------------------------- */
#define APP_CFG_WEATHER_KEY      CONFIG_APP_WEATHER_KEY
#define APP_CFG_CITY             CONFIG_APP_CITY
/* 留空 = 官方 https://api.seniverse.com；非空可指向本地 mock（允许 http 明文） */
#define APP_CFG_WEATHER_BASE_URL CONFIG_APP_WEATHER_BASE_URL
#define APP_CFG_WEATHER_OFFICIAL_BASE "https://api.seniverse.com"
/* 额度依据：免费额度按天计，10 分钟一轮会到 ~288 次/天，默认改 30 分钟（~48 次/天） */
#define APP_CFG_WEATHER_INTERVAL_MS  (CONFIG_APP_WEATHER_INTERVAL_MIN * 60 * 1000)
/* 生活指数变化慢：每 N 轮取一次，默认 3（~16 次/天） */
#define APP_CFG_WEATHER_LIFE_EVERY   (CONFIG_APP_WEATHER_LIFE_EVERY)
#define APP_CFG_WEATHER_HTTP_TIMEOUT_MS 8000

/* ---- 蓝牙（BLE HID 键盘） ------------------------------------------------ */
/* 配对口令：不是密钥，可在 menuconfig 改；6 位数字（DISP_ONLY 方式要求） */
#define APP_CFG_BLE_PASSKEY      CONFIG_APP_BLE_PASSKEY

/* ---- 本地时间 ------------------------------------------------------------ */
#define APP_CFG_TZ               CONFIG_APP_TZ
#define APP_CFG_TICK_MS          1000
