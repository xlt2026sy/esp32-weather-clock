#include "time_source.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/time.h>
#include <time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "cJSON.h"
#include "esp_http_client.h"
#include "mbedtls/md.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_sntp.h"

#include "app_config.h"
#include "app_wifi.h"
#include "clock_state.h"

static const char *TAG = "time_source";

#define TIME_RESP_MAX_LEN 512

static time_source_type_t s_active = TIME_SOURCE_NONE;
static bool s_sntp_started = false;
static char s_device_id[17] = { 0 };

/* ------------------------------------------------------------------------- */
/* 设备 ID                                                                    */
/* ------------------------------------------------------------------------- */

static bool is_lower_hex16(const char *s)
{
    if (s == NULL || strlen(s) != 16) {
        return false;
    }
    for (int i = 0; i < 16; i++) {
        char c = s[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
            return false;
        }
    }
    return true;
}

/*
 * 契约 A 要求 X-Device-Id 为 16 位小写 hex。
 * 未在 Kconfig 指定时由 base MAC（6 字节）派生：MAC(12 hex) + "0000"，
 * 保证同一块板子每次上电 ID 稳定（时间源侧可做限流/白名单）。
 */
static void resolve_device_id(void)
{
    if (is_lower_hex16(APP_CFG_DEVICE_ID)) {
        strlcpy(s_device_id, APP_CFG_DEVICE_ID, sizeof(s_device_id));
        ESP_LOGI(TAG, "设备 ID（来自 Kconfig）：%s", s_device_id);
        return;
    }
    if (APP_CFG_DEVICE_ID != NULL && APP_CFG_DEVICE_ID[0] != '\0') {
        ESP_LOGW(TAG, "CONFIG_APP_DEVICE_ID=\"%s\" 不是 16 位小写 hex，改用 MAC 派生", APP_CFG_DEVICE_ID);
    }

    uint8_t mac[6] = { 0 };
    esp_err_t err = esp_read_mac(mac, ESP_MAC_WIFI_STA);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "读取 MAC 失败：%s，使用占位 ID", esp_err_to_name(err));
        strlcpy(s_device_id, "0000000000000000", sizeof(s_device_id));
        return;
    }
    snprintf(s_device_id, sizeof(s_device_id), "%02x%02x%02x%02x%02x%02x0000",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    ESP_LOGI(TAG, "设备 ID（MAC 派生）：%s", s_device_id);
}

const char *time_source_device_id(void)
{
    return s_device_id;
}

/* ------------------------------------------------------------------------- */
/* 契约 A：sig = HMAC-SHA256(device_key, str(unix_ms)) 的小写 hex             */
/* ------------------------------------------------------------------------- */

static bool verify_sig(const char *sig_hex, const char *unix_ms_str)
{
    if (APP_CFG_DEVICE_KEY == NULL || APP_CFG_DEVICE_KEY[0] == '\0') {
        return true; /* 未配置密钥：不校验（本地 mock 场景） */
    }
    if (sig_hex == NULL || unix_ms_str == NULL) {
        ESP_LOGW(TAG, "响应缺少 sig 字段，无法校验");
        return false;
    }

    unsigned char digest[32] = { 0 };
    const mbedtls_md_info_t *info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    if (info == NULL) {
        ESP_LOGE(TAG, "mbedTLS 无 SHA256 信息结构");
        return false;
    }
    int rc = mbedtls_md_hmac(info,
                             (const unsigned char *)APP_CFG_DEVICE_KEY,
                             strlen(APP_CFG_DEVICE_KEY),
                             (const unsigned char *)unix_ms_str,
                             strlen(unix_ms_str),
                             digest);
    if (rc != 0) {
        ESP_LOGE(TAG, "mbedtls_md_hmac 失败 rc=%d", rc);
        return false;
    }
    char hex[65] = { 0 };
    for (int i = 0; i < 32; i++) {
        snprintf(hex + i * 2, 3, "%02x", digest[i]);
    }
    bool ok = (strcasecmp(hex, sig_hex) == 0);
    if (!ok) {
        ESP_LOGE(TAG, "sig 校验失败：期望 %s 实际 %s", hex, sig_hex);
    }
    return ok;
}

/* ------------------------------------------------------------------------- */
/* HTTP 时间源                                                                */
/* ------------------------------------------------------------------------- */

static void trim_trailing_slash(char *s)
{
    size_t n = strlen(s);
    while (n > 0 && s[n - 1] == '/') {
        s[--n] = '\0';
    }
}

static esp_err_t http_parse_and_apply(const char *body, time_source_type_t *out_type)
{
    cJSON *root = cJSON_Parse(body);
    if (root == NULL) {
        ESP_LOGE(TAG, "响应不是合法 JSON：%.120s", body);
        return ESP_ERR_INVALID_RESPONSE;
    }

    esp_err_t err = ESP_FAIL;
    cJSON *j_ms = cJSON_GetObjectItem(root, "unix_ms");
    cJSON *j_src = cJSON_GetObjectItem(root, "source");
    cJSON *j_tz = cJSON_GetObjectItem(root, "tz");
    cJSON *j_sig = cJSON_GetObjectItem(root, "sig");

    if (!cJSON_IsNumber(j_ms)) {
        ESP_LOGE(TAG, "响应缺少 unix_ms 数值字段");
        goto done;
    }

    int64_t unix_ms = (int64_t)(j_ms->valuedouble);
    /* 2001-09-09 < unix_ms < 2100-01-01 的合理区间，防止脏数据打坏走时 */
    if (unix_ms < 1000000000000LL || unix_ms > 4102444800000LL) {
        ESP_LOGE(TAG, "unix_ms 超出合理范围：%lld", (long long)unix_ms);
        goto done;
    }

    char ms_str[24];
    snprintf(ms_str, sizeof(ms_str), "%lld", (long long)unix_ms);
    if (!verify_sig(cJSON_GetStringValue(j_sig), ms_str)) {
        goto done;
    }

    struct timeval tv = {
        .tv_sec = (time_t)(unix_ms / 1000),
        .tv_usec = (suseconds_t)((unix_ms % 1000) * 1000),
    };
    if (settimeofday(&tv, NULL) != 0) {
        ESP_LOGE(TAG, "settimeofday 失败");
        goto done;
    }

    clock_state_set_synced(unix_ms, CLOCK_SRC_HTTP);
    ESP_LOGI(TAG, "契约 A 应答：source=%s tz=%s",
             cJSON_GetStringValue(j_src) ? cJSON_GetStringValue(j_src) : "?",
             cJSON_GetStringValue(j_tz) ? cJSON_GetStringValue(j_tz) : "?");
    if (out_type != NULL) {
        *out_type = TIME_SOURCE_HTTP;
    }
    err = ESP_OK;

done:
    cJSON_Delete(root);
    return err;
}

static esp_err_t http_fetch_time_once(void)
{
    char url[192];
    snprintf(url, sizeof(url), "%s", APP_CFG_TIME_BASE_URL);
    trim_trailing_slash(url);
    size_t used = strlen(url);
    snprintf(url + used, sizeof(url) - used, "/api/v1/time");

    esp_http_client_config_t cfg = {
        .url = url,
        .method = HTTP_METHOD_GET,
        .timeout_ms = APP_CFG_TIME_HTTP_TIMEOUT_MS,
        .disable_auto_redirect = true,
        .keep_alive_enable = false,
        /* 本轮只走明文 http（默认指向本地 mock），因此不配置 crt_bundle_attach。
         * 后续要换成 HTTPS 时间源时：把 base 改成 https:// 并在此加
         *   .crt_bundle_attach = esp_crt_bundle_attach,
         * （需要 CONFIG_MBEDTLS_CERTIFICATE_BUNDLE=y，且时间源证书链必须可信；
         *  不要用 .skip_cert_common_name_check 之类的跳过校验。 */
    };

    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (client == NULL) {
        ESP_LOGE(TAG, "esp_http_client_init 失败");
        return ESP_FAIL;
    }

    char ts_str[24];
    snprintf(ts_str, sizeof(ts_str), "%lld", (long long)time(NULL));
    esp_http_client_set_header(client, "X-Device-Id", s_device_id);
    esp_http_client_set_header(client, "X-Device-Ts", ts_str);
    esp_http_client_set_header(client, "Accept", "application/json");

    ESP_LOGI(TAG, "GET %s（X-Device-Id=%s X-Device-Ts=%s）", url, s_device_id, ts_str);

    esp_err_t err = esp_http_client_open(client, 0);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "连接时间源失败：%s", esp_err_to_name(err));
        esp_http_client_cleanup(client);
        return err;
    }

    if (esp_http_client_fetch_headers(client) < 0) {
        ESP_LOGW(TAG, "读取响应头失败（超时 %d ms）", APP_CFG_TIME_HTTP_TIMEOUT_MS);
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        return ESP_ERR_TIMEOUT;
    }

    int status = esp_http_client_get_status_code(client);
    char body[TIME_RESP_MAX_LEN] = { 0 };
    int total = 0;
    while (total < (int)sizeof(body) - 1) {
        int rd = esp_http_client_read(client, body + total, sizeof(body) - 1 - total);
        if (rd <= 0) {
            break;
        }
        total += rd;
    }
    body[total] = '\0';
    esp_http_client_close(client);
    esp_http_client_cleanup(client);

    if (status != 200) {
        /* 契约 A：4xx/5xx + {"error":"<code>"} */
        char err_code[48] = { 0 };
        cJSON *root = cJSON_Parse(body);
        if (root != NULL) {
            cJSON *j_err = cJSON_GetObjectItem(root, "error");
            if (cJSON_IsString(j_err)) {
                strlcpy(err_code, j_err->valuestring, sizeof(err_code));
            }
            cJSON_Delete(root);
        }
        ESP_LOGW(TAG, "时间源返回 HTTP %d，error=%s", status, err_code[0] ? err_code : "(无 error 字段)");
        return ESP_ERR_INVALID_RESPONSE;
    }

    return http_parse_and_apply(body, &s_active);
}

/* ------------------------------------------------------------------------- */
/* SNTP（两种身份："唯一路径" 与 "兜底"，名字不同，日志才不歧义）             */
/* ------------------------------------------------------------------------- */

/* 是否配置了 HTTP 时间源（空字符串 = 没有可用服务器）。
 * 第一次查询时算好并记下来：sntp 的来源名（"sntp" / "sntp-fallback"）
 * 与 clock_state 的来源枚举都由这一个标记决定，不会出现两处判据打架。 */
static bool s_http_configured;
static bool s_http_configured_known;

static bool http_source_configured(void)
{
    if (!s_http_configured_known) {
        s_http_configured = (APP_CFG_TIME_BASE_URL != NULL && APP_CFG_TIME_BASE_URL[0] != '\0');
        s_http_configured_known = true;
    }
    return s_http_configured;
}

static esp_err_t sntp_sync_and_wait(void)
{
    if (!s_sntp_started) {
        esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
        esp_sntp_setservername(0, "ntp.aliyun.com");
        esp_sntp_setservername(1, "ntp1.aliyun.com");
        esp_sntp_setservername(2, "pool.ntp.org");
        esp_sntp_init();
        s_sntp_started = true;
        ESP_LOGI(TAG, "SNTP 已启动：ntp.aliyun.com / ntp1.aliyun.com / pool.ntp.org");
    }

    const int wait_rounds = APP_CFG_TIME_SNTP_TIMEOUT_MS / 200;
    for (int i = 0; i < wait_rounds; i++) {
        if (sntp_get_sync_status() == SNTP_SYNC_STATUS_COMPLETED) {
            time_t now = time(NULL);
            if (now > 1000000000) {
                /* 没配 HTTP → SNTP 是主路径（CLOCK_SRC_SNTP_PRIMARY，名字 "sntp"）；
                 * 配了 HTTP 但失败了走到这里 → 真正的兜底（CLOCK_SRC_SNTP，"sntp-fallback"）。 */
                clock_state_set_synced((int64_t)now * 1000, http_source_configured()
                                                                ? CLOCK_SRC_SNTP
                                                                : CLOCK_SRC_SNTP_PRIMARY);
                s_active = TIME_SOURCE_SNTP;
                return ESP_OK;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    ESP_LOGW(TAG, "SNTP 在 %d ms 内未完成同步", APP_CFG_TIME_SNTP_TIMEOUT_MS);
    return ESP_ERR_TIMEOUT;
}

/* ------------------------------------------------------------------------- */
/* 常驻对时任务：开机不等网络，联网后自动对时，失败每 10 秒重试              */
/* ------------------------------------------------------------------------- */

#define TIME_SYNC_RETRY_MS      10000                  /* 未同步时的重试间隔 */
#define TIME_SYNC_PERIOD_MS     (6 * 60 * 60 * 1000)   /* 已同步后每 6 小时复核一次 */

static void time_sync_task(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "对时任务启动（异步：不阻塞启动，联网后立即对时）");
    for (;;) {
        if (!app_wifi_is_connected()) {
            /* 等 5 秒或等联网事件，二者谁先到都行；循环内不持有任何资源。
             * 未配置 SSID 时事件组不存在，wait 会立即返回 false——补一次睡眠，避免忙等。 */
            if (!app_wifi_wait_connected(5000)) {
                vTaskDelay(pdMS_TO_TICKS(5000));
            }
            continue;
        }
        esp_err_t err = time_source_init();
        if (err == ESP_OK) {
            vTaskDelay(pdMS_TO_TICKS(TIME_SYNC_PERIOD_MS));
        } else {
            vTaskDelay(pdMS_TO_TICKS(TIME_SYNC_RETRY_MS));
        }
    }
}

esp_err_t time_source_start_sync(void)
{
    BaseType_t ok = xTaskCreate(time_sync_task, "time_sync", 6144, NULL, 4, NULL);
    return (ok == pdPASS) ? ESP_OK : ESP_ERR_NO_MEM;
}

/* ------------------------------------------------------------------------- */
/* 对外接口                                                                   */
/* ------------------------------------------------------------------------- */

esp_err_t time_source_init(void)
{
    if (s_device_id[0] == '\0') {
        resolve_device_id();
    }

    /* 不等 WiFi：没有联网就直接返回，让调用方（time_sync 任务）稍后重试。
     * 早先这里等 15 秒，会把开机流程卡住，违反「不卡启动」。 */
    if (!app_wifi_is_connected()) {
        ESP_LOGD(TAG, "WiFi 尚未连接，本次对时跳过（time_sync 任务会重试）");
        return ESP_ERR_INVALID_STATE;
    }

    /* 没配 HTTP 时间源：不发起任何请求、不刷"连接失败"，直接把 SNTP 当主路径 */
    if (!http_source_configured()) {
        ESP_LOGI(TAG, "时间源：仅 SNTP（未配置 HTTP 时间源）");
        if (sntp_sync_and_wait() == ESP_OK) {
            return ESP_OK;
        }
        s_active = TIME_SOURCE_NONE;
        ESP_LOGE(TAG, "SNTP 未能完成同步：时钟保持未同步状态（会周期性重试）");
        return ESP_FAIL;
    }

    for (int attempt = 1; attempt <= APP_CFG_TIME_HTTP_MAX_ATTEMPTS; attempt++) {
        ESP_LOGI(TAG, "HTTP 时间源第 %d/%d 次尝试", attempt, APP_CFG_TIME_HTTP_MAX_ATTEMPTS);
        if (http_fetch_time_once() == ESP_OK) {
            s_active = TIME_SOURCE_HTTP;
            return ESP_OK;
        }
        if (attempt < APP_CFG_TIME_HTTP_MAX_ATTEMPTS) {
            vTaskDelay(pdMS_TO_TICKS(500));
        }
    }

    ESP_LOGW(TAG, "HTTP 时间源不可用 → 回落 SNTP 兜底");
    if (sntp_sync_and_wait() == ESP_OK) {
        return ESP_OK;
    }

    s_active = TIME_SOURCE_NONE;
    ESP_LOGE(TAG, "时间源与 SNTP 均失败：时钟保持未同步状态（会周期性重试）");
    return ESP_FAIL;
}

int64_t time_source_get_unix_ms(void)
{
    return clock_state_get_unix_ms();
}

bool time_source_clock_is_valid(void)
{
    return clock_state_is_synced();
}

time_source_type_t time_source_get_active(void)
{
    return s_active;
}

const char *time_source_name(time_source_type_t t)
{
    switch (t) {
    case TIME_SOURCE_HTTP: return "http-aliyun";
    /* SNTP 有两种身份：没配 HTTP 时它是唯一路径（"sntp"），配了但失败才是兜底 */
    case TIME_SOURCE_SNTP: return http_source_configured() ? "sntp-fallback" : "sntp";
    default:               return "none";
    }
}
