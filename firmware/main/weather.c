#include "weather.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"

#include "app_config.h"

static const char *TAG = "weather";

#define WEATHER_RESP_MAX_LEN 2048

static weather_now_t s_now;
static weather_life_t s_life;
static SemaphoreHandle_t s_lock;
static uint32_t s_cycles;   /* 刷新轮次，用于生活指数降频 */

static void weather_lock(void)
{
    if (s_lock != NULL) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
    }
}

static void weather_unlock(void)
{
    if (s_lock != NULL) {
        xSemaphoreGive(s_lock);
    }
}

static void copy_str(char *dst, size_t dst_len, const char *src)
{
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    strlcpy(dst, src, dst_len);
}

/* ------------------------------------------------------------------------- */
/* 解析：严格按心知 v3 官方结构                                               */
/* {"results":[{"location":{...},"now":{...},"last_update":"..."}]}           */
/* ------------------------------------------------------------------------- */

static const char *jstr(const cJSON *obj, const char *key)
{
    cJSON *item = cJSON_GetObjectItem((cJSON *)obj, key);
    return cJSON_IsString(item) ? item->valuestring : NULL;
}

esp_err_t weather_parse_now(const char *json, weather_now_t *out)
{
    if (json == NULL || out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    cJSON *root = cJSON_Parse(json);
    if (root == NULL) {
        ESP_LOGE(TAG, "weather/now 响应不是合法 JSON");
        return ESP_ERR_INVALID_RESPONSE;
    }

    esp_err_t err = ESP_ERR_INVALID_RESPONSE;
    cJSON *results = cJSON_GetObjectItem(root, "results");
    cJSON *first = cJSON_IsArray(results) ? cJSON_GetArrayItem(results, 0) : NULL;
    if (first == NULL) {
        ESP_LOGW(TAG, "weather/now 缺少 results[0]：%.120s", json);
        goto done;
    }

    cJSON *loc = cJSON_GetObjectItem(first, "location");
    cJSON *now = cJSON_GetObjectItem(first, "now");
    if (!cJSON_IsObject(loc) || !cJSON_IsObject(now)) {
        ESP_LOGW(TAG, "weather/now 缺少 location 或 now 节点");
        goto done;
    }

    memset(out, 0, sizeof(*out));
    copy_str(out->city, sizeof(out->city), jstr(loc, "name"));
    copy_str(out->text, sizeof(out->text), jstr(now, "text"));
    copy_str(out->code, sizeof(out->code), jstr(now, "code"));
    const char *temp = jstr(now, "temperature");
    out->temperature = (temp != NULL) ? atoi(temp) : 0;
    copy_str(out->last_update, sizeof(out->last_update), jstr(first, "last_update"));
    out->valid = true;
    err = ESP_OK;

done:
    cJSON_Delete(root);
    return err;
}

esp_err_t weather_parse_life(const char *json, weather_life_t *out)
{
    if (json == NULL || out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    cJSON *root = cJSON_Parse(json);
    if (root == NULL) {
        ESP_LOGE(TAG, "life/suggestion 响应不是合法 JSON");
        return ESP_ERR_INVALID_RESPONSE;
    }

    esp_err_t err = ESP_ERR_INVALID_RESPONSE;
    cJSON *results = cJSON_GetObjectItem(root, "results");
    cJSON *first = cJSON_IsArray(results) ? cJSON_GetArrayItem(results, 0) : NULL;
    if (first == NULL) {
        ESP_LOGW(TAG, "life/suggestion 缺少 results[0]");
        goto done;
    }

    cJSON *sugg = cJSON_GetObjectItem(first, "suggestion");
    if (!cJSON_IsArray(sugg)) {
        ESP_LOGW(TAG, "life/suggestion 缺少 suggestion 数组");
        goto done;
    }

    memset(out, 0, sizeof(*out));
    copy_str(out->last_update, sizeof(out->last_update), jstr(first, "last_update"));

    int found = 0;
    cJSON *item = NULL;
    cJSON_ArrayForEach(item, sugg) {
        const char *type = jstr(item, "type");
        const char *brief = jstr(item, "brief");
        const char *details = jstr(item, "details");
        if (type == NULL) {
            continue;
        }
        if (strcmp(type, "dressing") == 0) {
            copy_str(out->dressing_brief, sizeof(out->dressing_brief), brief);
            copy_str(out->dressing_details, sizeof(out->dressing_details), details);
            found++;
        } else if (strcmp(type, "sport") == 0) {
            copy_str(out->sport_brief, sizeof(out->sport_brief), brief);
            copy_str(out->sport_details, sizeof(out->sport_details), details);
            found++;
        } else if (strcmp(type, "car_washing") == 0) {
            copy_str(out->car_washing_brief, sizeof(out->car_washing_brief), brief);
            copy_str(out->car_washing_details, sizeof(out->car_washing_details), details);
            found++;
        }
    }

    out->valid = (found > 0);
    err = out->valid ? ESP_OK : ESP_ERR_NOT_FOUND;

done:
    cJSON_Delete(root);
    return err;
}

/* ------------------------------------------------------------------------- */
/* HTTPS 取 JSON（心知官方契约要求 https，走 IDF 证书包）                     */
/* ------------------------------------------------------------------------- */

static bool url_is_https(const char *url)
{
    return strncmp(url, "https://", 8) == 0;
}

static esp_err_t http_get_json(const char *url, char *buf, size_t buf_len, int *out_status)
{
    bool https = url_is_https(url);

    esp_http_client_config_t cfg = {
        .url = url,
        .method = HTTP_METHOD_GET,
        .timeout_ms = APP_CFG_WEATHER_HTTP_TIMEOUT_MS,
        .keep_alive_enable = false,
    };
    if (https) {
#if CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
        /* 走官方 https 时用 IDF 证书包校验 api.seniverse.com。
         * 关掉证书包（Component config -> mbedTLS -> Certificate Bundle）会导致
         * 天气请求失败，但对时/走时不受影响（天气是可选功能）。 */
        cfg.crt_bundle_attach = esp_crt_bundle_attach;
#else
        ESP_LOGW(TAG, "未启用 mbedTLS 证书包，https 天气请求可能因证书校验失败");
#endif
    } else {
        /* 明文 http（本地 mock）：不初始化 TLS，也不会带上证书包 */
        ESP_LOGD(TAG, "天气请求使用明文 http：%s", url);
    }

    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (client == NULL) {
        return ESP_FAIL;
    }

    esp_err_t err = esp_http_client_open(client, 0);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "连接心知天气失败：%s", esp_err_to_name(err));
        esp_http_client_cleanup(client);
        return err;
    }
    if (esp_http_client_fetch_headers(client) < 0) {
        ESP_LOGW(TAG, "读取心知天气响应头失败");
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        return ESP_ERR_TIMEOUT;
    }

    int status = esp_http_client_get_status_code(client);
    if (out_status != NULL) {
        *out_status = status;
    }

    int total = 0;
    while (total < (int)buf_len - 1) {
        int rd = esp_http_client_read(client, buf + total, buf_len - 1 - total);
        if (rd <= 0) {
            break;
        }
        total += rd;
    }
    buf[total] = '\0';
    esp_http_client_close(client);
    esp_http_client_cleanup(client);

    if (status != 200) {
        ESP_LOGW(TAG, "心知天气返回 HTTP %d：%.120s", status, buf);
        return ESP_ERR_INVALID_RESPONSE;
    }
    return ESP_OK;
}

/* ------------------------------------------------------------------------- */
/* 端点拼接：base 可被 Kconfig 覆盖（本地 mock 联调 / 自建代理）               */
/* ------------------------------------------------------------------------- */

static const char *weather_base_url(void)
{
    if (APP_CFG_WEATHER_BASE_URL != NULL && APP_CFG_WEATHER_BASE_URL[0] != '\0') {
        return APP_CFG_WEATHER_BASE_URL;
    }
    return APP_CFG_WEATHER_OFFICIAL_BASE;
}

static void build_endpoint(char *out, size_t out_len, const char *path, const char *extra_query)
{
    char base[160];
    strlcpy(base, weather_base_url(), sizeof(base));
    size_t n = strlen(base);
    while (n > 0 && base[n - 1] == '/') {
        base[--n] = '\0';
    }
    snprintf(out, out_len, "%s%s?key=%s&location=%s&language=zh-Hans%s",
             base, path, APP_CFG_WEATHER_KEY, APP_CFG_CITY,
             (extra_query != NULL) ? extra_query : "");
}

/* ------------------------------------------------------------------------- */
/* 无 key 时的内置 mock（不联网也能看到显示链路是通的）                       */
/* ------------------------------------------------------------------------- */

static void load_mock(void)
{
    weather_now_t now = { 0 };
    now.valid = true;
    copy_str(now.city, sizeof(now.city), APP_CFG_CITY);
    copy_str(now.text, sizeof(now.text), "晴");
    copy_str(now.code, sizeof(now.code), "0");
    now.temperature = 23;
    copy_str(now.last_update, sizeof(now.last_update), "mock");

    weather_life_t life = { 0 };
    life.valid = true;
    copy_str(life.dressing_brief, sizeof(life.dressing_brief), "较舒适");
    copy_str(life.dressing_details, sizeof(life.dressing_details), "建议着薄外套；mock 数据");
    copy_str(life.sport_brief, sizeof(life.sport_brief), "较适宜");
    copy_str(life.sport_details, sizeof(life.sport_details), "户外运动注意补水；mock 数据");
    copy_str(life.car_washing_brief, sizeof(life.car_washing_brief), "适宜");
    copy_str(life.car_washing_details, sizeof(life.car_washing_details), "未来一天无雨；mock 数据");
    copy_str(life.last_update, sizeof(life.last_update), "mock");

    weather_lock();
    s_now = now;
    s_life = life;
    weather_unlock();
}

/* ------------------------------------------------------------------------- */
/* 对外接口                                                                   */
/* ------------------------------------------------------------------------- */

esp_err_t weather_init(void)
{
    if (s_lock == NULL) {
        s_lock = xSemaphoreCreateMutex();
        if (s_lock == NULL) {
            ESP_LOGE(TAG, "创建 weather 互斥锁失败");
            return ESP_ERR_NO_MEM;
        }
    }
    memset(&s_now, 0, sizeof(s_now));
    memset(&s_life, 0, sizeof(s_life));

    if (APP_CFG_WEATHER_KEY == NULL || APP_CFG_WEATHER_KEY[0] == '\0') {
        ESP_LOGW(TAG, "未配置心知天气 key（CONFIG_APP_WEATHER_KEY 为空）—— 使用内置 mock 数据，不发网络请求");
    } else {
        ESP_LOGI(TAG, "天气模块就绪：城市=%s base=%s（key 长度 %d）",
                 APP_CFG_CITY, weather_base_url(), (int)strlen(APP_CFG_WEATHER_KEY));
        ESP_LOGI(TAG, "刷新周期 %d 分钟，生活指数每 %d 轮取一次",
                 CONFIG_APP_WEATHER_INTERVAL_MIN, CONFIG_APP_WEATHER_LIFE_EVERY);
    }
    s_cycles = 0;
    return ESP_OK;
}

esp_err_t weather_refresh(void)
{
    if (s_lock == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    if (APP_CFG_WEATHER_KEY == NULL || APP_CFG_WEATHER_KEY[0] == '\0') {
        load_mock();
        return ESP_OK; /* 未配置 key：返回内置 mock，不算错误 */
    }

    char url[384];
    char body[WEATHER_RESP_MAX_LEN];
    esp_err_t result = ESP_OK;

    /* 生活指数降频：每 APP_CFG_WEATHER_LIFE_EVERY 轮取一次（第 0 轮取） */
    const uint32_t every = (APP_CFG_WEATHER_LIFE_EVERY > 0) ? APP_CFG_WEATHER_LIFE_EVERY : 1;
    bool include_life = ((s_cycles % every) == 0);
    s_cycles++;
    ESP_LOGI(TAG, "天气刷新第 %lu 轮：本轮%s取生活指数（每 %lu 轮一次）",
             (unsigned long)(s_cycles - 1), include_life ? "" : "不", (unsigned long)every);

    build_endpoint(url, sizeof(url), "/v3/weather/now.json", "&unit=c");
    int status = 0;
    esp_err_t err = http_get_json(url, body, sizeof(body), &status);
    if (err == ESP_OK) {
        weather_now_t now = { 0 };
        if (weather_parse_now(body, &now) == ESP_OK) {
            weather_lock();
            s_now = now;
            weather_unlock();
            ESP_LOGI(TAG, "实时天气：%s %s %d°C（更新 %s）",
                     now.city, now.text, now.temperature, now.last_update);
        } else {
            result = ESP_ERR_INVALID_RESPONSE;
        }
    } else {
        result = err;
    }

    if (!include_life) {
        ESP_LOGI(TAG, "本轮跳过生活指数（保留上次值）");
        return result;
    }

    build_endpoint(url, sizeof(url), "/v3/life/suggestion.json", NULL);
    err = http_get_json(url, body, sizeof(body), &status);
    if (err == ESP_OK) {
        weather_life_t life = { 0 };
        if (weather_parse_life(body, &life) == ESP_OK) {
            weather_lock();
            s_life = life;
            weather_unlock();
            ESP_LOGI(TAG, "生活指数：穿衣=%s 运动=%s 洗车=%s",
                     life.dressing_brief, life.sport_brief, life.car_washing_brief);
        } else {
            result = ESP_ERR_INVALID_RESPONSE;
        }
    } else if (result == ESP_OK) {
        result = err;
    }

    if (result != ESP_OK) {
        ESP_LOGW(TAG, "天气拉取失败：%s（保留上次成功值，界面标注离线）", esp_err_to_name(result));
    }
    return result;
}

void weather_get_now(weather_now_t *out)
{
    if (out == NULL) {
        return;
    }
    weather_lock();
    *out = s_now;
    weather_unlock();
}

void weather_get_life(weather_life_t *out)
{
    if (out == NULL) {
        return;
    }
    weather_lock();
    *out = s_life;
    weather_unlock();
}

bool weather_has_data(void)
{
    weather_lock();
    bool v = s_now.valid;
    weather_unlock();
    return v;
}
