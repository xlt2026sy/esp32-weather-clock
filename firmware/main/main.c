/*
 * ESP32-S3 天气时钟 —— 骨架固件入口
 *
 * 编排顺序（与 AGENTS.md ①「数据流」一致）：
 *   NVS → 时区 → 芯片自检 → display/keypad/hid → WiFi → 时间源 → 每秒 tick → 天气定时
 *
 * 当前范围：MAX7219 / 4x4 键盘仍是接口 + stub；BLE HID 键盘已是真实现
 * （NimBLE + esp_hid，见 hid_kb_ble.c），按键按"主机是否连接"自动在
 * 键盘模式 / 本机设置模式之间切换（仲裁点 input_dispatch_key()）；
 * 对时（HTTP 时间源 + SNTP 兜底）与心知天气是真实实现。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_psram.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "nvs_flash.h"

#include "app_config.h"
#include "app_wifi.h"
#include "board_config.h"
#include "clock_state.h"
#include "display.h"
#include "hid_kb.h"
#include "keypad.h"
#include "time_source.h"
#include "weather.h"

static const char *TAG = "main";

/* ------------------------------------------------------------------------- */
/* 自检信息                                                                   */
/* ------------------------------------------------------------------------- */

static const char *chip_model_name(esp_chip_model_t model)
{
    switch (model) {
    case CHIP_ESP32:   return "ESP32";
    case CHIP_ESP32S2: return "ESP32-S2";
    case CHIP_ESP32S3: return "ESP32-S3";
    default:           return "其他/未知型号";
    }
}

static void log_self_check(void)
{
    esp_chip_info_t info = { 0 };
    esp_chip_info(&info);

    uint32_t flash_size = 0;
    esp_err_t err = esp_flash_get_size(NULL, &flash_size);
    if (err != ESP_OK) {
        flash_size = 0;
    }

    bool psram_on = esp_psram_is_initialized();
    size_t psram_size = psram_on ? esp_psram_get_size() : 0;

    uint8_t mac[6] = { 0 };
    esp_read_mac(mac, ESP_MAC_WIFI_STA);

    ESP_LOGI(TAG, "======== ESP32 天气时钟 启动（骨架固件）========");
    ESP_LOGI(TAG, "芯片：%s rev=%d.%d 核数=%d", chip_model_name(info.model),
             info.revision / 100, info.revision % 100, info.cores);
    ESP_LOGI(TAG, "主频：%d MHz（Kconfig 默认值）", CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ);
    ESP_LOGI(TAG, "Flash：%lu KB（约 %lu MB）", (unsigned long)(flash_size / 1024),
             (unsigned long)(flash_size / (1024 * 1024)));
    ESP_LOGI(TAG, "PSRAM：%s（本项目故意不启用）", psram_on ? "已启用" : "未启用");
    if (psram_on) {
        ESP_LOGW(TAG, "检测到 PSRAM %u KB，但 sdkconfig 未开 CONFIG_SPIRAM，本轮不会使用它",
                 (unsigned)psram_size);
    }
    ESP_LOGI(TAG, "ESP-IDF：%s / target=%s", IDF_VER, CONFIG_IDF_TARGET);
    ESP_LOGI(TAG, "MAC(STA)：%02x:%02x:%02x:%02x:%02x:%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    ESP_LOGI(TAG, "板型假设：ESP32-S3-DevKitC-1 (N16R8)，引脚见 board_config.h（全部待实物核对）");
    ESP_LOGI(TAG, "空闲堆：%lu 字节", (unsigned long)esp_get_free_heap_size());
}

static void apply_timezone(void)
{
    /* POSIX TZ 字符串（默认 CST-8 = 北京时间），settimeofday 之后再 localtime 才能拿到本地时间 */
    setenv("TZ", APP_CFG_TZ, 1);
    tzset();
    ESP_LOGI(TAG, "时区：%s", APP_CFG_TZ);
}

static esp_err_t init_nvs(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS 需要擦除（%s），擦除后重试", esp_err_to_name(err));
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NVS 初始化失败：%s（WiFi 凭据保存会不可用）", esp_err_to_name(err));
    } else {
        ESP_LOGI(TAG, "NVS 就绪");
    }
    return err;
}

/* ------------------------------------------------------------------------- */
/* 每秒 tick                                                                  */
/* ------------------------------------------------------------------------- */

static void log_tick(uint32_t tick)
{
    if (!clock_state_is_synced()) {
        ESP_LOGW(TAG, "tick #%lu | 时间未同步（等待时间源）", (unsigned long)tick);
        return;
    }
    int64_t unix_ms = clock_state_get_unix_ms();
    time_t secs = (time_t)(unix_ms / 1000);
    struct tm tmv = { 0 };
    localtime_r(&secs, &tmv);
    char buf[32] = { 0 };
    strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tmv);

    ESP_LOGI(TAG, "tick #%lu | 本地时间 %s | 源=%s | 上次对时=%lld",
             (unsigned long)tick, buf, clock_state_source_name(),
             (long long)(clock_state_last_sync_unix_ms() / 1000));
}

static void push_clock_to_display(void)
{
    display_clock_t dc = { 0 };
    if (clock_state_is_synced()) {
        int64_t unix_ms = clock_state_get_unix_ms();
        time_t secs = (time_t)(unix_ms / 1000);
        struct tm tmv = { 0 };
        localtime_r(&secs, &tmv);
        dc.hour = tmv.tm_hour;
        dc.minute = tmv.tm_min;
        dc.second = tmv.tm_sec;
        dc.synced = true;
        dc.source = clock_state_source_name();
    } else {
        dc.synced = false;
        dc.source = "none";
    }
    display_show_clock(&dc);
}

static void push_weather_to_display(void)
{
    weather_now_t now = { 0 };
    weather_get_now(&now);
    display_weather_t dw = {
        .valid = now.valid,
        .city = now.city,
        .text = now.text,
        .temperature = now.temperature,
    };
    display_show_weather(&dw);
}

/* 天气任务：与 1 秒 tick 解耦，避免 HTTPS 阻塞走时打印 */
static void weather_task(void *arg)
{
    (void)arg;
    if (!app_wifi_wait_connected(30000)) {
        ESP_LOGW(TAG, "天气任务：WiFi 未连接，先装载本地数据");
    }
    for (;;) {
        esp_err_t err = weather_refresh();
        if (err == ESP_OK) {
            push_weather_to_display();
        } else {
            ESP_LOGW(TAG, "天气刷新失败：%s", esp_err_to_name(err));
            push_weather_to_display();
        }
        vTaskDelay(pdMS_TO_TICKS(APP_CFG_WEATHER_INTERVAL_MS));
    }
}

/* ------------------------------------------------------------------------- */
/* 输入仲裁：键盘模式 / 本机设置模式（产品决策：按主机是否连接自动切换）       */
/* ------------------------------------------------------------------------- */
/*
 * 规则（没有手动开关）：
 *   主机已连接   → 所有矩阵键盘按键优先走 HID 上报，本机设置按键功能让位；
 *   主机未连接   → 自动回到本机设置态（含"蓝牙协议栈根本没起来"的情况）；
 *   上报失败一次 → 立即按本机模式处理这枚按键并 WARN，不重试、不阻塞。
 * 状态判据只有一个：hid_kb_is_connected()（协议栈就绪 && 主机已连接）。
 */
#define INPUT_MODE_LOG_MIN_INTERVAL_MS 1000 /* 连接抖动时的日志限速 */

static bool s_hid_mode;                 /* 上一次观察到的输入态 */
static bool s_mode_logged;              /* 是否已经打印过初始态 */
static int64_t s_mode_log_ms;
static int64_t s_hid_fail_log_ms;       /* 上报失败的 WARN 限速 */
static uint32_t s_local_key_count;

/* 输入态变化时打印一次（边沿触发 + 1 秒限速：不随按键刷屏） */
static void input_mode_log_if_changed(void)
{
    bool hid_mode = hid_kb_is_connected();
    if (s_mode_logged && hid_mode == s_hid_mode) {
        return;
    }
    int64_t now_ms = esp_timer_get_time() / 1000;
    if (s_mode_logged && (now_ms - s_mode_log_ms) < INPUT_MODE_LOG_MIN_INTERVAL_MS) {
        s_hid_mode = hid_mode; /* 抖动：状态照记，日志不刷 */
        return;
    }
    s_hid_mode = hid_mode;
    s_mode_logged = true;
    s_mode_log_ms = now_ms;
    if (hid_mode) {
        ESP_LOGI(TAG, "输入态：键盘（按键将发送到主机）");
    } else {
        ESP_LOGI(TAG, "输入态：本机设置（按键仅作用于本机）");
    }
}

/* 本机设置模式的处理：**占位实现**。
 * 真正的时钟设置状态机（改时/改分/切显示/省电…）下一轮做；
 * 现在只做"能被观测到"的最小动作：显示 + 计数，绝不阻塞主循环。 */
static void input_local_key_handle(const keypad_event_t *ev)
{
    s_local_key_count++;
    char line[16];
    snprintf(line, sizeof(line), "按键 %c", ev->key);
    display_show_message(line, "本机设置（占位）");
    ESP_LOGD(TAG, "本机设置收到按键 '%c'（累计 %lu 次；真状态机待做）",
             ev->key, (unsigned long)s_local_key_count);
}

/* 唯一的按键消费入口（仲裁点）：谁想处理按键都必须经过这里 */
static void input_dispatch_key(const keypad_event_t *ev)
{
    if (ev == NULL) {
        return;
    }
    input_mode_log_if_changed();

    if (!s_hid_mode) {
        input_local_key_handle(ev);
        return;
    }

    esp_err_t err = hid_kb_send_keypad_key(ev->key);
    if (err == ESP_OK) {
        return;
    }
    /* 主机中途断开：一次失败即回退本机模式，不重试、不等待；WARN 也限速 */
    int64_t now_ms = esp_timer_get_time() / 1000;
    if ((now_ms - s_hid_fail_log_ms) >= INPUT_MODE_LOG_MIN_INTERVAL_MS) {
        s_hid_fail_log_ms = now_ms;
        ESP_LOGW(TAG, "上报主机失败（%s）→ 这枚按键按本机设置处理", esp_err_to_name(err));
    } else {
        ESP_LOGD(TAG, "上报主机失败（%s），已按本机设置处理", esp_err_to_name(err));
    }
    input_local_key_handle(ev);
}

static void handle_keypad_events(void)
{
    keypad_event_t ev;
    input_mode_log_if_changed(); /* 没有按键时也要能观察到连接/断开 */
    while (keypad_poll(&ev)) {
        ESP_LOGI(TAG, "按键 '%c'（row=%u col=%u）", ev.key,
                 (unsigned)ev.row, (unsigned)ev.col);
        input_dispatch_key(&ev);
    }
}

/* ------------------------------------------------------------------------- */
/* app_main                                                                   */
/* ------------------------------------------------------------------------- */

void app_main(void)
{
    log_self_check();
    apply_timezone();
    init_nvs();

    display_init();
    keypad_init();
    esp_err_t hid_err = hid_kb_init();
    if (hid_err != ESP_OK) {
        ESP_LOGW(TAG, "HID 初始化失败：%s（键盘功能禁用，其余子系统照常）",
                 esp_err_to_name(hid_err));
    }

    weather_init();
    app_wifi_start();

    ESP_LOGI(TAG, "开始对时（HTTP 时间源优先，失败回落 SNTP；异步，不阻塞启动）…");
    esp_err_t ts_err = time_source_start_sync();
    if (ts_err != ESP_OK) {
        ESP_LOGE(TAG, "创建对时任务失败：%s（时间将不会自动同步）", esp_err_to_name(ts_err));
    }
    push_clock_to_display();
    push_weather_to_display();

    BaseType_t ok = xTaskCreate(weather_task, "weather", 6144, NULL, 3, NULL);
    if (ok != pdPASS) {
        ESP_LOGE(TAG, "创建天气任务失败（天气将不刷新）");
    }

    uint32_t tick = 0;
    for (;;) {
        tick++;
        log_tick(tick);
        push_clock_to_display();
        handle_keypad_events();

        /* 对时重试由 time_sync 任务负责（每 10 秒），主循环不再自己打 HTTP/SNTP，
         * 保证走时与按键永远不被网络阻塞。 */

        vTaskDelay(pdMS_TO_TICKS(APP_CFG_TICK_MS));
    }
}
