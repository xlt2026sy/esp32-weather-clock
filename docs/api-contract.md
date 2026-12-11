# 设备⇄服务契约（权威）

| 项 | 值 |
| --- | --- |
| 文档版本 | v1.0 |
| 契约范围 | A：阿里云时间接口（设备对时）；B：心知天气 v3（天气与生活指数） |
| 适用固件 | ESP-IDF v5.4.4 / esp32s3 / firmware/ 工程 |
| 状态 | 设备侧与 mock 侧均已按本文字段实现；真实服务细节待用户提供（见第 6 节） |

## 0. 本文地位与通用规则

### 0.1 权威性

1. 本文是两份对外契约的**唯一权威来源**。字段名、类型、错误码、超时值以本文表格为准。
2. `tools/mock_server/time_mock.py`、`tools/mock_server/weather_mock.py` 与本文表格**逐字段一致**；`tools/mock_server/contract_test.py` 会把本文中的 JSON 示例块解析出来，和 mock 的真实响应做结构比对（`shape()` 递归比对键名与类型）。文档改了不改 mock、或 mock 改形状不改文档，单测当场失败。
3. 固件（firmware/）实现与本契约冲突时，**先改固件**；确需改契约，按 0.3 的流程升版本。

### 0.2 类型约定

| 记号 | 含义 |
| --- | --- |
| string | UTF-8 字符串；HTTP 传输时为 UTF-8 JSON |
| integer | JSON 整数；`unix_ms` 语义上为 int64 |
| string(数字) | 心知 v3 官方把数值以**字符串**返回（如温度 "23"）。设备必须按字符串解析，**不得**假定为整数 |
| 必填=是 | 设备收到缺失该字段的响应即视为契约违约，按失败处理并进入降级 |

### 0.3 版本与兼容规则

1. **向后兼容（不升版本）**：只允许**新增**字段。设备实现必须忽略未知字段（不得因多字段报错、不得做白名单校验）。
2. **破坏性变更（必须升版本）**：删除字段、重命名字段、改类型、改单位、改错误码语义、改签名覆盖范围。升版本时**同一次提交**必须完成四件事：
   - 更新本文（版本号 + 变更记录）；
   - 更新对应 mock；
   - 更新 `contract_test.py` 断言；
   - 同步更新固件解析代码（由固件负责人确认）。
3. 版本号出现在响应可选字段 `api_version` 时以响应为准；本轮不上该字段，默认 v1。
4. 变更记录：

| 版本 | 日期 | 变更 |
| --- | --- | --- |
| v1.0 | 本轮 | 首版：钉死 A/B 两份契约、mock 与回归单测 |
| v1.0-r2 | 本轮 | 仅更正部署默认值说明：`CONFIG_APP_TIME_BASE_URL` 默认空 = 只用 SNTP，`127.0.0.1:8080` 只是 mock 监听地址/示例形态。契约字段、错误码、超时预算、sig 算法均未变，故不升契约版本 |

---

## 1. 契约 A：阿里云时间接口

### 1.1 端点

| 项 | 值 |
| --- | --- |
| 方法 | `GET` |
| 路径 | `/api/v1/time` |
| base URL | Kconfig `CONFIG_APP_TIME_BASE_URL`，**默认空字符串**（`Kconfig.projbuild:17 default ""`） |
| 生产地址 | **待用户提供**（见 6.1）；固件侧必须做成可配置项，禁止硬编码域名 |
| 传输 | 明文 HTTP 本轮允许（内网/本地 mock）；生产建议 HTTPS，固件侧预留 TLS 开关 |
| 响应 Content-Type | `application/json; charset=utf-8` |

**部署默认值（与契约字段无关，只说明固件怎么配）**：`CONFIG_APP_TIME_BASE_URL` 默认留空，含义是 **不启用 HTTP 时间源、只用 SNTP**（启动日志打印"时间源：仅 SNTP（未配置 HTTP 时间源）"）。要启用契约 A，必须填**设备可达**的地址，例如 `http://192.168.1.20:8080`（你 PC 的局域网 IP，不是本机回环）。

注意：**设备上的 `127.0.0.1` 就是 ESP32 自己**，填它必然连不上。`http://127.0.0.1:8080` 在本仓库只出现于两种用途——本地 mock 进程的**监听地址**、以及 1.8 节 JSON 示例里的**形态示例**；它**不是**固件默认值。

### 1.2 请求头

| 头 | 类型 | 必填 | 含义 | 示例 |
| --- | --- | --- | --- | --- |
| `X-Device-Id` | string | 是 | 设备唯一 ID：**16 位小写十六进制**。来源：`CONFIG_APP_DEVICE_ID`；留空则由 WiFi STA MAC 派生（12 位小写 hex 后接 `0000`，同板稳定，便于服务端限流/白名单）；两者都不可用时回落 `0000000000000000` 并打日志。大写、长度不符、非 hex 均判非法 | `0123456789abcdef` |
| `X-Device-Ts` | string(数字) | 是 | 设备侧当前 UNIX **秒**。设备未同步时允许为本机开机秒数，仅供服务端排障/防重放参考，**不得**用于对时 | `1750000000` |
| `Accept` | string | 否 | 建议 `application/json` | `application/json` |

本轮不带设备密钥、不带 Authorization；鉴权方式待用户确认（见 6.2）。

### 1.3 成功响应 200 字段表

| 字段 | 类型 | 必填 | 含义 | 示例 |
| --- | --- | --- | --- | --- |
| `unix_ms` | integer (int64) | 是 | 服务端当前 UNIX 毫秒时间戳；设备据此设置系统时间 | `1750000000123` |
| `tz` | string | 是 | IANA 时区名。服务端固定返回 `Asia/Shanghai`；设备实际时区由 `CONFIG_APP_TZ`（POSIX 串，默认 `CST-8`）设置，响应里的 `tz` 仅用于日志与界面标注，未知值按 `Asia/Shanghai` 记录 | `Asia/Shanghai` |
| `source` | string | 是 | 时间来源标识，仅供排障显示，设备**不得**据此分支逻辑 | `aliyun-ecs` |
| `sig` | string | 是 | 响应签名，64 位**小写** hex，算法见 1.4 | `9a7bbde32619224f780f9c3f5c6738d9c9b02453544e2944680746f37e2feea0` |

设备侧解析要求：只读取上述四个字段；出现额外字段一律忽略（0.3 兼容规则）。另外固件对 `unix_ms` 做合理区间校验（约 2001-09-09 ≤ t ≤ 2100-01-01，即 `[1000000000000, 4102444800000]`），越界视为失败进入 1.7 降级；服务端不得返回 1970 或 3000 年这类占位值。

### 1.4 sig 签名算法（与设备侧"本轮可选校验"）

```text
sig = lower_hex( HMAC-SHA256( key = device_key, msg = ASCII(str(unix_ms)) ) )
```

要点：

1. 消息是被签名的 `unix_ms` 的**十进制字符串**，不是 JSON、不是二进制、**不补零不含单位**（例如 `1750000000123`）。
2. `device_key` 是设备与服务端共享的对称密钥，UTF-8 编码；本地 mock 从环境变量 `MOCK_DEVICE_KEY` 读取，缺省 `dev-secret`。
3. 输出为 64 个小写 hex 字符。设备侧比较时先做长度校验，再逐字节比较。
4. 本轮示例自洽性：当 `device_key = "dev-secret"`、`unix_ms = 1750000000123` 时，`sig = 9a7bbde32619224f780f9c3f5c6738d9c9b02453544e2944680746f37e2feea0`。该值由 `contract_test.py` 独立重算校验。

**设备侧校验策略（当前固件实现：`firmware/main/time_source.c::verify_sig`）**：

- 校验开关就是"是否配了密钥"：`CONFIG_APP_DEVICE_KEY` 非空 → 校验；为空 → 不校验（本地 mock 场景）。**没有**单独的 verify 开关。
- 校验失败（含响应缺 `sig`）视为"时间源不可信"：不采信该响应的 `unix_ms`，按 1.7 第 2 步回落 SNTP。
- 服务端必须输出 64 位**小写** hex；设备侧比较放宽为不区分大小写（`strcasecmp`），该宽松**不得**反过来放宽服务端输出要求。
- 无论是否校验，固件都打印 `source` 与 `sig` 前 8 位，便于现场排障与售后复现。

### 1.5 错误码表

错误响应体统一为单字段对象：`{"error": "<机器可读 code>"}`，**不含**人类文案（文案由设备侧映射成本地中文字符串，避免固件内置长文本）。

| HTTP | `error` | 触发条件 | 设备侧动作 | mock 是否实现 |
| --- | --- | --- | --- | --- |
| 400 | `missing_device_id` | 缺少 `X-Device-Id` | 视为失败→1.7 | 是 |
| 400 | `invalid_device_id` | 非 16 位小写 hex | 视为失败→1.7 | 是 |
| 400 | `missing_device_ts` | 缺少 `X-Device-Ts` | 视为失败→1.7 | 是 |
| 400 | `invalid_device_ts` | 非十进制数字 | 视为失败→1.7 | 是 |
| 404 | `not_found` | 路径不存在 | 视为失败→1.7 | 是 |
| 405 | `method_not_allowed` | 非 GET（响应带 `Allow: GET`） | 视为失败→1.7 | 是 |
| 500 | `internal_error` | 服务端内部错误 | 视为失败→1.7 | 否（固件必须按通用失败处理） |
| 503 | `time_source_unavailable` | 上游时间源不可用 | 视为失败→1.7 | 否（同上） |

设备侧错误处理总则：**任何** 4xx/5xx、任何无法解析的响应体、任何超时，都走 1.7 降级链；不得因为状态码不同而重试或采信半截响应。

### 1.6 超时与重试

| 项 | 值 | 说明 |
| --- | --- | --- |
| 单次超时 | 3000 ms | 一次尝试的**总预算**（`APP_CFG_TIME_HTTP_TIMEOUT_MS`），整体超时，不拆成"连接 + 读"两段叠加 |
| 尝试次数 | 最多 2 次，间隔 500 ms | `APP_CFG_TIME_HTTP_MAX_ATTEMPTS=2` + 失败后 `vTaskDelay(500ms)`；最坏约 6.5 s 后必然进入 SNTP |
| 不重试的失败 | 4xx/5xx、JSON 解析失败、`sig` 不匹配、`unix_ms` 越界 | 只有连接/超时类失败才值得第 2 次尝试；服务端已明确拒绝时重试无意义 |
| 未同步重试 | 30 s | `APP_CFG_TIME_RETRY_INTERVAL_MS`，仅"未同步"期间生效；已同步后的复对时周期由固件策略决定（非契约硬约束） |

HTTP 选项：`Connection: close`（不复用长连接，省 RAM），不发 `Accept-Encoding`（避免 gzip 解压代码）。

### 1.7 设备侧降级顺序（硬约束）

1. **HTTP 时间源**：按 1.1/1.2 请求，每次尝试总预算 3000 ms、最多 2 次（1.6）。成功则设置系统时间，标记 `time_synced = true`，`time_source = aliyun-http`。
2. **失败 → SNTP**：对 `ntp.aliyun.com`（备用 `pool.ntp.org`）发起 SNTP，单次超时 **10000 ms**（`APP_CFG_TIME_SNTP_TIMEOUT_MS`；SNTP 需多次报文往返，故比 HTTP 放宽）。成功则设置系统时间，`time_synced = true`，`time_source = sntp`。
3. **再失败 → 保留旧时间并标记未同步**：不改系统时间，`time_synced = false`，界面时间区域显示"未同步"标记（例如时间前的 `~` 或状态行提示），并记录最近一次失败原因（HTTP 状态码 / 超时 / 解析失败）。**不得**用编译期固定时间冒充已同步。

降级链只在一次对时流程内走一遍，不递归回退；下一次周期重新从第 1 步开始。

### 1.8 契约 A 示例

成功（HTTP 200）——与 `contract_test.py::TimeContractTest.test_12` 比对，sig 可由 `dev-secret` 与该 `unix_ms` 重算得出：

```json
{
  "unix_ms": 1750000000123,
  "tz": "Asia/Shanghai",
  "source": "aliyun-ecs",
  "sig": "9a7bbde32619224f780f9c3f5c6738d9c9b02453544e2944680746f37e2feea0"
}
```

错误（HTTP 400/404/405/500/503 共用此形状，`error` 取值见 1.5）：

```json
{
  "error": "missing_device_id"
}
```

mock 辅助端点 `GET /api/v1/health`（**非设备契约**，仅供联调与 CI 探活）：

```json
{
  "status": "ok",
  "service": "aliyun-time-mock",
  "skew_seconds": 0
}
```

---

## 2. 契约 B：心知天气 v3（官方形状，不改造）

官方文档：`https://seniverse.yuque.com/books/share/dden7z/ivvys5`（字段含义以官方为准；本文只钉死**设备实际依赖**的形状）。

### 2.1 端点与查询参数

| 端点 | 方法 | 用途 |
| --- | --- | --- |
| `GET https://api.seniverse.com/v3/weather/now.json` | GET | 实况天气 |
| `GET https://api.seniverse.com/v3/life/suggestion.json` | GET | 生活指数 |

| 参数 | 类型 | 必填 | 含义 | 示例 |
| --- | --- | --- | --- | --- |
| `key` | string | 是 | 心知分配的产品密钥；缺失/空 → AP010001 | `SDaxxxxxxx` |
| `location` | string | 是 | 城市 ID / 中文名 / 拼音城市名（URL 编码）；固件取 `CONFIG_APP_CITY`，默认 `beijing`；缺失/空 → AP010002 | `beijing` |
| `language` | string | 否 | 固定 `zh-Hans`（本设备界面为简体中文） | `zh-Hans` |
| `unit` | string | 否 | 仅实况端点：`c`（摄氏，默认）或 `f`；本设备固定 `c`，其它值 → AP010003 | `c` |

请求建议带 `Accept: application/json`；**单次超时 8000 ms**（`APP_CFG_WEATHER_HTTP_TIMEOUT_MS`，HTTPS 握手与证书校验较重，比契约 A 放宽）；失败不重试，等下个刷新周期。

### 2.2 weather/now 字段表（设备实际依赖）

| 字段 | 类型 | 必填 | 含义 | 示例 |
| --- | --- | --- | --- | --- |
| `results` | array | 是 | 结果数组；本设备只取 `results[0]`，长度恒为 1 | 见示例 |
| `results[0].location.id` | string | 是 | 城市 ID（心知分配）；设备**不解析**，仅透传 | `692E92669C0C` |
| `results[0].location.name` | string | 是 | 城市中文名，用于界面标题 | `北京` |
| `results[0].location.country` | string | 是 | 国家代码 | `CN` |
| `results[0].location.timezone` | string | 是 | IANA 时区名 | `Asia/Shanghai` |
| `results[0].location.path` | string | 是 | 层级路径字符串；真实服务形如 `城市,省,国家`，设备不做分词 | `北京` |
| `results[0].now.text` | string | 是 | 天气现象中文文本，直接上屏（按 ≤8 汉字排版） | `晴` |
| `results[0].now.code` | string(数字) | 是 | 天气现象代码，数字**字符串**（`"0"`=晴）；按字符串比较，不转 int | `0` |
| `results[0].now.temperature` | string(数字) | 是 | 温度，数字**字符串**，单位由 `unit` 决定；可含负号 | `23` |
| `results[0].last_update` | string | 是 | 数据更新时间，ISO 8601 **带时区偏移** | `2025-01-01T12:00:00+08:00` |

### 2.3 life/suggestion 字段表（设备实际依赖）

| 字段 | 类型 | 必填 | 含义 | 示例 |
| --- | --- | --- | --- | --- |
| `results[0].location` | object | 是 | 同 2.2 的 location 五个字段 | — |
| `results[0].suggestion` | array | 是 | 生活指数数组；免费版返回 3 项，设备按 `type` 匹配，**不依赖顺序** | 见示例 |
| `results[0].suggestion[].type` | string | 是 | 指数类型；本项目使用 `dressing`（穿衣）、`sport`（运动）、`car_washing`（洗车） | `dressing` |
| `results[0].suggestion[].brief` | string | 是 | 简述，按 ≤8 汉字排版 | `较冷` |
| `results[0].suggestion[].details` | string | 是 | 详情长文本；设备只显示前 2 行，不做换行规划 | `建议着厚外套加毛衣等服装。` |
| `results[0].last_update` | string | 是 | 同上 | `2025-01-01T12:00:00+08:00` |

设备侧必须容忍：`suggestion` 中出现未知 `type`（忽略）、少于 3 项（缺哪项就不显示哪项）、多出 3 项（只取已知三项）。

### 2.4 错误与限流

**本项目 mock 与固件约定的错误形状**（真实服务错误体字段待用真实 key 抓包确认，见 6.5）：

| HTTP | `status` | `status_code` | `status_text` | 触发条件 |
| --- | --- | --- | --- | --- |
| 400 | `failed` | `AP010001` | `missing parameter: key` | key 缺失或为空 |
| 400 | `failed` | `AP010002` | `missing parameter: location` | location 缺失或为空 |
| 400 | `failed` | `AP010003` | `invalid parameter: unit` | unit 不在 `c`/`f` |
| 404 | `failed` | `AP020001` | `resource not found` | 路径不存在 |
| 405 | `failed` | `AP020002` | `method not allowed` | 非 GET（带 `Allow: GET`） |

设备侧处理：错误体解析**必须宽松**——只要能取到 `status_code` 就记录它；解析失败则只记录 HTTP 状态码。任何错误都保留上一次成功的天气数据并标记"数据陈旧（显示最后更新时间）"，不显示空白。

限流（待真实套餐确认，6.4）：遇到 429 或 `status_code` 表示超限时，按指数退避（1×/2×/4× 刷新周期，最多 3 次），并在界面标注数据陈旧。

### 2.5 免费额度提示

1. 免费版额度以心知控制台为准（**待用户提供**数值与到期日）。请勿假定额度足够。
2. 当前固件调用量（单设备）：刷新周期 `APP_CFG_WEATHER_INTERVAL_MS` = 10 分钟，每周期请求实况 + 生活指数共 2 次 → 144 周期/天 → 约 **288 次/天·设备**；多设备请乘以台数。
3. **风险提示**：288 次/天很可能超出免费额度（免费版通常为日内数百次量级，务必以控制台账单核实）。额度不足时首选把周期拉长到 ≥30 分钟（约 96 次/天），其次退化为只取实况。
4. 禁止：失败即立刻重试、把 key 写进日志、把 key 写进 `sdkconfig.defaults`。

### 2.6 key 注入方式（绝不入库）

| 途径 | 用途 | 规则 |
| --- | --- | --- |
| Kconfig `CONFIG_APP_WEATHER_KEY` | **唯一**注入点 | 定义在 `firmware/main/Kconfig.projbuild`；默认空字符串；空 = 不发网络请求（走 2.7 内置演示数据） |
| `idf.py --project-dir firmware menuconfig` | 现场填写 | 结果落在 `firmware/sdkconfig`（已 gitignore，绝不入库） |
| `firmware/sdkconfig.defaults` | 仓库内默认值 | **不得**出现任何真实 key，只允许空默认；CI 注入方式当前未提供（如需请走 0.3 变更流程新增 Kconfig 覆盖机制） |

**红线**：key 不得出现在 git 跟踪的文件、不得出现在 `sdkconfig.defaults`、不得出现在日志与串口打印、不得出现在提交信息。缺 key 时固件必须走 mock（2.7）。

### 2.7 无 key 时的行为

`CONFIG_APP_WEATHER_KEY` 为空 → 固件**不发起任何网络请求**，直接使用编译内置的演示数据（`firmware/main/weather.c` 的 mock 分支），界面标注"演示数据"。判定基于**编译期配置是否为空**，不做联网探测，也不做降级重试。

已知限制（固件侧待办，不影响本契约字段）：当前固件把心知域名 `api.seniverse.com` 硬编码在 URL 模板里，**没有** weather base URL 配置项。若要设备指向本地 `tools/mock_server/weather_mock.py`（该 mock 自身监听 `127.0.0.1:8081`，设备上须换成 PC 局域网 IP），需先在 Kconfig 增加 `CONFIG_APP_WEATHER_BASE_URL`；在此之前本地 weather mock 仅服务于单测与手工 HTTP 联调。

### 2.8 契约 B 示例

实况（`location=北京`；mock 的 `location.id` 由城市名 md5 前 12 位大写生成，真实服务返回自己的 ID，设备不解析该值）：

```json
{
  "results": [
    {
      "location": {
        "id": "692E92669C0C",
        "name": "北京",
        "country": "CN",
        "timezone": "Asia/Shanghai",
        "path": "北京"
      },
      "now": {
        "text": "晴",
        "code": "0",
        "temperature": "23"
      },
      "last_update": "2025-01-01T12:00:00+08:00"
    }
  ]
}
```

生活指数：

```json
{
  "results": [
    {
      "location": {
        "id": "692E92669C0C",
        "name": "北京",
        "country": "CN",
        "timezone": "Asia/Shanghai",
        "path": "北京"
      },
      "suggestion": [
        {
          "type": "dressing",
          "brief": "较冷",
          "details": "建议着厚外套加毛衣等服装，体弱人群注意保暖。"
        },
        {
          "type": "sport",
          "brief": "较不宜",
          "details": "天气寒冷，推荐在室内进行休闲运动。"
        },
        {
          "type": "car_washing",
          "brief": "较适宜",
          "details": "未来一天无雨，风力较小，擦洗汽车至少能保持一天。"
        }
      ],
      "last_update": "2025-01-01T12:00:00+08:00"
    }
  ]
}
```

错误（`status_code` 取值见 2.4）：

```json
{
  "status": "failed",
  "status_code": "AP010001",
  "status_text": "missing parameter: key"
}
```

---

## 3. 本地 mock 服务（联调用，非设备契约）

| 脚本 | 端点 | 说明 |
| --- | --- | --- |
| `tools/mock_server/time_mock.py` | `GET /api/v1/time`、`GET /api/v1/health`、`GET /` | 契约 A；默认端口 8080 |
| `tools/mock_server/weather_mock.py` | `GET /v3/weather/now.json`、`GET /v3/life/suggestion.json`、`GET /health` | 契约 B；默认端口 8081 |

启动：

```text
python tools/mock_server/time_mock.py --port 8080
python tools/mock_server/time_mock.py --port 8080 --skew 120
python tools/mock_server/weather_mock.py --port 8081
```

参数与环境变量：

| 项 | 默认 | 说明 |
| --- | --- | --- |
| `--host` | `127.0.0.1` | 监听地址 |
| `--port` | time:8080 / weather:8081 | `0` 表示内核分配（单测用法） |
| `--skew` | `0` | 仅 time_mock：时间偏移秒数，可为负；`sig` 随偏移后的 `unix_ms` 一起变化 |
| `MOCK_DEVICE_KEY` | `dev-secret` | 仅 time_mock：签名密钥 |

可 import 的可测入口（单测依赖，改名即破坏 CI）：

| 模块 | 入口 | 返回 |
| --- | --- | --- |
| `time_mock` | `create_server(host="127.0.0.1", port=0, *, skew=0, signing_key=None, quiet=True)` | 未启动的 `ThreadingHTTPServer` 实例 |
| `weather_mock` | `create_server(host="127.0.0.1", port=0, *, quiet=True)` | 同上 |

两个 mock 都只用标准库（`http.server`/`hmac`/`hashlib`/`json`/`datetime`），不联网、不读本地文件、无第三方依赖；`port=0` 供单测起临时端口，不占固定端口。

---

## 4. 一致性保障：单测 ↔ 契约条目映射

命令：`python tools/mock_server/contract_test.py`（标准库 `unittest`，退出码 0 即通过；`scripts/verify.ps1` 的 V1 第 3 项就是它）。

| 用例 | 覆盖的契约条目 |
| --- | --- |
| `TimeContractTest.test_01_success_has_exactly_the_four_contract_fields` | 1.3 字段表：字段集合恰为 4 个、`unix_ms` 为整数、`tz`/`source` 取值 |
| `test_02_sig_recomputes_independently` | 1.4 签名算法；sig 为 64 位小写 hex |
| `test_03_unix_ms_tracks_wall_clock` | 1.3 `unix_ms` 语义（与本地时钟偏差 <5s） |
| `test_04_missing_device_id_is_400` | 1.5 `missing_device_id`；错误体单字段形状 |
| `test_05_invalid_device_id_is_400` | 1.2 设备 ID 必须 16 位小写 hex；1.5 `invalid_device_id` |
| `test_06_missing_device_ts_is_400` | 1.5 `missing_device_ts` |
| `test_07_invalid_device_ts_is_400` | 1.2 `X-Device-Ts` 十进制；1.5 `invalid_device_ts` |
| `test_08_unknown_path_is_404_with_error_code` | 1.5 `not_found` |
| `test_09_wrong_method_is_405_with_error_code` | 1.5 `method_not_allowed` |
| `test_10_skew_shifts_unix_ms_and_signature_follows` | 3 节 `--skew`；1.4 签名跟随 `unix_ms` |
| `test_11_health_endpoint` | 1.8 health 示例字段 |
| `test_12_doc_example_matches_live_response` | 1.8 示例与 1.3 逐字段一致；示例 sig 自洽 |
| `WeatherContractTest.test_01_now_shape` | 2.2 字段表（含 `temperature`/`code` 为字符串） |
| `test_02_now_last_update_is_iso8601_with_offset` | 2.2 `last_update` ISO 8601 带 +08:00 |
| `test_03_suggestion_shape` | 2.3 字段表；三项 `type` 集合 |
| `test_04_suggestion_last_update_is_iso8601` | 2.3 `last_update` |
| `test_05_missing_key_is_documented_error_shape` | 2.4 `AP010001` |
| `test_06_missing_location_is_documented_error_shape` | 2.4 `AP010002` |
| `test_07_invalid_unit_is_documented_error_shape` | 2.4 `AP010003`；2.1 `unit` 取值 |
| `test_08_unknown_path_is_404` | 2.4 `AP020001` |
| `test_09_doc_examples_match_live_response` | 2.8 两段示例与 mock 逐字段一致 |

---

## 5. 契约变更流程（写进 PR 检查单）

1. 改本文（表格 + 示例 + 变更记录 + 版本号）。
2. 改对应 mock（`time_mock.py` / `weather_mock.py`）。
3. 改 `contract_test.py` 断言。
4. 跑 `python tools/mock_server/contract_test.py` → 必须 `OK`；跑 `scripts/verify.ps1` → V1/V2 全 PASS。
5. 通知固件负责人同步解析代码（跨人变更，不得单方面合入）。

---

## 6. 待用户提供（阻塞真实联调，不阻塞本地开发）

| 编号 | 事项 | 现状 | 影响 |
| --- | --- | --- | --- |
| 6.1 | 真实阿里云时间接口地址与路径 | 固件 `CONFIG_APP_TIME_BASE_URL` 默认空 → 默认只用 SNTP；本地 mock 监听 `127.0.0.1:8080`，要连它必须改填 PC 的局域网 IP（如 `http://192.168.1.20:8080`） | 默认不发任何 HTTP 请求；未填地址时契约 A 的整条路径无法在设备上验证，只能靠 SNTP |
| 6.2 | 鉴权方式（是否需 `Authorization`/时间戳签名请求/IP 白名单/证书） | 本轮请求不带鉴权头 | 真实服务可能 401/403，需补请求头与 TLS |
| 6.3 | `device_key` 分发与轮换策略、是否按 `X-Device-Id` 一机一密 | mock 单一密钥 `dev-secret` | 决定 sig 能否真正作为防串改手段；决定固件是否开启 1.4 的校验开关 |
| 6.4 | 心知天气 key、套餐与免费额度、超额行为 | 无 key，走 mock | 无法验证真实返回；限流退避参数只能按经验设 |
| 6.5 | 心知真实错误体样例（字段名是否与 2.4 一致）、429 的 `status_code` | 2.4 为本项目约定形状 | 错误文案映射可能对不上真实服务 |
| 6.6 | 生产是否强制 HTTPS、设备根证书如何更新 | 明文 HTTP 兜底 | TLS 开启后固件 RAM 与证书同步策略待定 |
| 6.7 | 天气 `location` 用的是城市 ID 还是中文名（影响 URL 编码与显示） | mock 两者都接受；固件默认 `beijing` | 真实服务对中文名编码/重名行为需确认 |
| 6.8 | 是否给固件加 `CONFIG_APP_WEATHER_BASE_URL`（指向本地 mock 或自建代理） | 当前硬编码心知域名 | 无此项则无法把设备指向本地 weather_mock，也无法走企业代理 |
| 6.9 | `X-Device-Id` 是否改为一机一随机（当前由 MAC 派生，可被推断） | MAC 派生 + `0000` 后缀 | 影响服务端限流/白名单策略与设备隐私 |

> 上述任何一项确认后，只改本文对应表格 + mock + 单测，不推翻其它已定决策。
