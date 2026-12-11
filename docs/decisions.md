# 决策记录（ADR）

格式：每条写「背景 / 决策 / 后果 / 假设与推翻成本」。**决策一旦落地，改它需要新增一条 ADR 而不是就地改写**——这样后来的人能看到为什么当初这么选。

条目状态只有三种：`已采纳`（团队已定）、`假设`（依赖外部事实，可能被实物推翻）、`已废弃`（配合替代它的 ADR 编号）。

---

## ADR-001 · 用 ESP-IDF 原生工程，不用 PlatformIO

- **状态**：已采纳
- **背景**：项目同时需要 WiFi、HTTPS（心知天气）、BLE HID、SPI（MAX7219）与 I2C（DS3231）。PlatformIO 与 ESP-IDF 都能覆盖，但 PlatformIO 的 IDF 版本由平台包自己管，锁定粒度比原生工程粗；而本机已经装好、且已实测可用的正是 ESP-IDF v5.4.4。
- **决策**：用 ESP-IDF v5.4.4 原生工程，`firmware/` 作为工程根，一切命令走 `idf.py --project-dir firmware`，构建入口收敛到 `scripts/*.ps1`。
- **后果**：
  - 正面：框架版本与文档、CI 镜像、诊断信息三者一致；出问题查的是 IDF 官方文档而不是平台适配层；BLE HID 与 SNTP 这类底层能力直接可用。
  - 负面：上手门槛高于 PlatformIO（Python 3.11 / 执行策略 / export / 全角路径下的 kconfgen 与 ccache，共五个环境坑，见 [toolchain.md](toolchain.md)）；没有 IDE 一站式体验。
  - 缓解：坑 1–4 已封进 `scripts/bootstrap.ps1`；坑 5（全角路径下的 ccache/ninja）只能靠构建前设 `$env:CCACHE_DISABLE='1'` 或纯 ASCII junction 绕过；`.devcontainer/` 提供一条容器化等价路径（本机无 Docker，未验证）。
- **假设与推翻成本**：假设「团队靠脚本而不是 IDE 构建」。若日后必须用 PlatformIO，改的是：`scripts/*.ps1` 全部五个脚本、`AGENTS.md` ③④、`docs/toolchain.md`、`.devcontainer/`，固件源码基本不动。

## ADR-002 · 本轮只交付 harness + 可编译骨架，不做完整功能

- **状态**：已采纳
- **背景**：硬件未到货，屏、键盘、RTC 均无法实测；如果现在就写完整功能，等于在没有反馈的情况下堆代码，返工成本最高。
- **决策**：本轮交付四件事——文档层（本仓库的 `AGENTS.md` 与 `docs/`）、脚本层（`scripts/*.ps1`）、契约层（`docs/api-contract.md` + `tools/mock_server/` 契约单测）、可编译骨架固件（`app_main` 编排 + 各模块接口）。屏与键盘只做接口 + stub。
- **后果**：
  - 正面：V1/V2 今天就能自动判定；硬件到货后只需替换 stub 实现，业务编排不用重写。
  - 负面：`app_main` 里存在只打印不做事的初始化行，容易被误读成「功能已完成」——所以 `PROGRESS.md` 与 V3/V4 一律标 PENDING/未验证。
- **假设与推翻成本**：假设骨架的模块边界（见 [architecture.md](architecture.md)）在实现阶段不需要推翻。若某个模块边界错得离谱，改 `firmware/main/` 的头文件与本文档，不影响文档层与脚本层。

## ADR-003 · 时间源用自建阿里云 HTTP 接口，SNTP 只作兜底

- **状态**：已采纳
- **背景**：需要有可信时间，但又不想在设备里塞一堆公网 NTP 依赖（NTP 在很多网络环境里被拦，且无法携带设备身份）。自建 HTTP 接口可以带设备身份与签名校验，也方便在本地用 mock 复现。
- **决策**：对时主路径为 `GET {base}/api/v1/time`；`CONFIG_APP_TIME_BASE_URL` **默认留空**（`Kconfig.projbuild:17` 的 `default ""`，kconfgen 产出 `#define CONFIG_APP_TIME_BASE_URL ""`）——留空时**一个 HTTP 请求都不发，直接用 SNTP**，填了才走 HTTP（本地 mock 要填 PC 的局域网 IP，因为设备上的 127.0.0.1 是它自己）；请求头 `X-Device-Id`（16 位小写 hex）与 `X-Device-Ts`（UNIX 秒）；设备侧超时 **3000ms**；成功则校验 `sig = HMAC-SHA256(device_key, str(unix_ms))`，失败或非 200 立即回落 SNTP，不阻塞启动。字段级定义见 [api-contract.md](api-contract.md)（权威）。
- **后果**：
  - 正面：时间来源可控、可签名、可本地复现；断网时仍有 SNTP 与 DS3231 两个降级层。
  - 负面：多了一个要维护的服务端；签名校验失败必须有明确日志，否则现场会误判成「云挂了」。
  - 风险：`http://` 而非 `https://` 意味着报文可被中间人改写——签名校验就是这个设计的安全底线，不能为了「先跑通」关掉。
- **假设与推翻成本**：假设服务端由本项目维护、地址经 Kconfig 注入（默认留空即纯 SNTP）。若改为第三方授时服务，改 `docs/api-contract.md`、`tools/mock_server/time_mock.py` 与 `contract_test.py`、以及固件的 time 模块与 Kconfig 默认值；不要只改固件。

## ADR-004 · 天气用心知天气 v3 官方契约，key 走 Kconfig，无 key 走 mock

- **状态**：已采纳
- **背景**：需要一个中文天气源，且要能在没有账号的情况下让任何人跑通构建与自检。
- **决策**：严格使用心知天气 v3 官方契约（`/v3/weather/now.json` 与 `/v3/life/suggestion.json`），字段名一个都不改、不做聚合；API key 只经 Kconfig（`idf.py --project-dir firmware menuconfig`）注入，仓库里不出现真实值；key 为空时 weather 模块走本地 mock 数据，日志明确标注「mock」。
- **后果**：
  - 正面：换城市/换语言只需改参数；没有 key 的人也能跑完 V1–V3；密钥泄露面最小。
  - 负面：mock 与真实数据两条路径都要维护，容易出现「mock 能跑、真 key 报错」——所以 mock 必须按官方契约原样构造字段。
- **假设与推翻成本**：假设心知 v3 契约在项目周期内保持兼容。若官方改版或换供应商，改 `docs/api-contract.md`、weather 模块解析、`weather_mock.py` 与 `contract_test.py`；固件的显示层不受影响（它只吃解析后的结构）。

## ADR-005 · 屏与键盘本轮只留接口 + stub，硬件进 BOM

- **状态**：已采纳
- **背景**：MAX7219（SPI）与 4x4 矩阵键盘（GPIO 扫描）都需要实物才能验证时序与电气特性；在没有硬件的情况下写驱动，只会写出「编译过、跑起来不对」的代码。
- **决策**：本轮冻结 `ui_*` 与 `input_*` 的接口签名，实现留 stub（返回成功、不操作硬件）；具体元件与外壳放进 [bom-and-enclosure.md](bom-and-enclosure.md)（子代理 B 交付）。
- **后果**：
  - 正面：业务编排今天就能编译通过；硬件到货只替换实现，接口不变。
  - 负面：stub 阶段无法验证显示排版与按键手感，V4 的人工项全部押后。
- **假设与推翻成本**：假设接口签名够用。若实现阶段发现需要改签名（例如显示要支持滚动），改 `firmware/main/` 的头文件与 [architecture.md](architecture.md) 的模块表即可，属于允许的演进。

## ADR-006 · 板型假设 ESP32-S3-DevKitC-1 (N16R8)

- **状态**：**假设**（待实物核对）
- **背景**：硬件未到货，需要先定一个能编译、能写引脚表的具体板型，否则并行工作无法对齐。
- **决策**：按 ESP32-S3-DevKitC-1、型号 N16R8（16MB flash + 8MB PSRAM）假设；引脚表见 [pinmap.md](pinmap.md)，与 `firmware/main/board_config.h` 必须逐行一致，全部标注「待实物核对」。
- **后果**：所有引脚与 flash 配置都挂在这个假设上；假设错了，表现为上电黑屏、外设不响应或反复复位，且极难定位。
- **假设与推翻成本**：实物到手先做一件事——**逐脚核对**，而不是先写代码。推翻时同步改三处：`firmware/main/board_config.h`、[pinmap.md](pinmap.md)、`firmware/sdkconfig.defaults`（若 flash 容量不同），并更新本条 ADR 状态。

## ADR-007 · 故意不启用 PSRAM

- **状态**：已采纳（含假设）
- **背景**：N16R8 标称带 8MB PSRAM，但本项目的数据量极小（时间、天气文本、生活指数三项），全部放内部 SRAM 绰绰有余；而一旦在 `sdkconfig.defaults` 里开 PSRAM，换一块没有 PSRAM 的板子（例如 N8、N4）就会起不来或反复复位。
- **决策**：不启用 PSRAM，也不依赖任何 `heap_caps_malloc(MALLOC_CAP_SPIRAM)`；flash 保守按 **8MB** 配置，不因标称 16MB 就铺满分区。
- **后果**：
  - 正面：对板子的要求降到最低，任何 ESP32-S3 模组都能起；配置项少，出问题面窄。
  - 负面：将来若要加图片/大缓冲，会撞 SRAM 上限——到时候是「新增一条 ADR 打开 PSRAM」，而不是悄悄改配置。
- **假设与推翻成本**：假设内存需求不超过内部 SRAM。推翻时改 `firmware/sdkconfig.defaults`（加 PSRAM 配置项）并更新本条与 [toolchain.md](toolchain.md) 的 target 小节，同时明确要求 R8 板。

## ADR-008 · 本轮不引入 MQTT / OTA / 云端账号体系

- **状态**：已采纳
- **背景**：摆件的核心价值是「摆着就准」，不是远程可控。MQTT 与 OTA 都会引入 broker、凭据、失败重试与版本管理，属于本轮之外的复杂度。
- **决策**：设备只做两件对外的事——取时间（HTTP）与取天气（HTTPS），另加 BLE HID 与主机通信；不做 MQTT、不做 OTA、不做账号与多设备管理。
- **后果**：正面是攻击面与状态机大幅缩小；负面是固件升级只能靠 USB 重新烧录，摆件装进外壳后升级需要拆机——因此修改前要更依赖 V1/V2 门禁。
- **假设与推翻成本**：假设「不远程升级」可接受。推翻时新增 ADR，并考虑分区表（当前按 8MB 保守配置，OTA 需要双 app 分区）与回滚策略。

## ADR-009 · 不引入 managed components（禁止 idf_component.yml）

- **状态**：已采纳
- **背景**：ESP-IDF 的组件管理器很方便，但会把依赖版本与下载来源带进构建，让「换台机器能不能编过」变成网络问题；本项目用到的能力 IDF 自带组件全覆盖。
- **决策**：不使用 `idf_component.yml`，不产生 `managed_components/`；只允许 IDF 内置组件（`esp_http_client`、`esp_wifi`、`nvs_flash`、`bt`、`driver`、`mbedtls` 等）。需要新库时先加 ADR。
- **后果**：正面是构建可离线复现、依赖面可控；负面是缺少第三方生态便利（例如某些图形/JSON 辅助库），只能自己写或精简用内置能力。
- **假设与推翻成本**：假设内置组件够用（JSON 用 `cJSON` 即可）。推翻时新增 ADR，并在 `docs/toolchain.md` 增加「首次构建需要联网拉组件」的说明与离线镜像方案。

## ADR-010 · 输入模式自动仲裁（主机连着就发主机，否则回本机设置）

- **状态**：已采纳（产品决策，用户拍板）
- **背景**：这块板子有两个身份——大部分时间它是一台**时钟**（按键用于本机设置），偶尔它是一只**小键盘**（按键要发到 PC/手机上打字）。如果做成手动开关，用户得先记得「现在是什么模式」，还要每次插拔都手动切一次，忘切就会在记事本里打出一串意外字符。
- **决策**：模式由连接状态**自动**决定，不做手动开关。仲裁点唯一：`firmware/main/main.c:243 input_dispatch_key()`（唯一调用点 `main.c:277`）；判据唯一：`hid_kb_is_connected()`（`hid_kb.h:56` / `hid_kb.c:181`）= 协议栈就绪 **且** 主机已连接。主机已连接 → 按键优先走 HID，本机设置让位；断开 / 未连接 / BLE 起不来 → 自动回本机设置。切换日志边沿触发 + 1 秒限速（`INPUT_MODE_LOG_MIN_INTERVAL_MS`）：`输入态：键盘（按键将发送到主机）` / `输入态：本机设置（按键仅作用于本机）`。上报失败一次即按本机处理这枚按键并 WARN，不重试不阻塞。
- **后果**：
  - 正面：零心智负担；插上电脑就能打字，拔掉就是一个表；不需要额外按键或菜单项，也不怕忘切模式。
  - 负面：**不在主机旁边时看不到「当前是什么模式」的物理指示**（只有串口日志），要靠用户知道「连着就是键盘」这条规则；将来若加屏显，应在首屏给一个模式角标。
  - 风险：连接抖动时日志刷屏——已用 1 秒限速 + 边沿触发压住（不是无限打印）。
- **假设与推翻成本**：假设「用户不希望手动选模式」。若日后要加手动开关（例如同时连着主机但想改本机时间），改 `main.c` 的仲裁点（加一个 override 标志 + 触发方式）、`hid_kb.h` 判据接口的语义说明、[ble-keyboard.md](ble-keyboard.md) §5 与本节，并补 V4-B 的人工项；**判据本身（is_connected）不用改**，这是留给未来的解耦点。

## ADR-011 · BLE HID 用 NimBLE + IDF 自带 esp_hid，零手写 GATT

- **状态**：已采纳
- **背景**：要做一只 BLE 键盘，需要「BLE 控制器 + host 栈 + HID over GATT 服务」三件套。自己写 GATT 表意味着手抄 HID 规范、自己管 CCCD 与报告描述符，出错难查；Bluedroid 是 dual-mode 栈，而 S3 根本没有经典蓝牙。
- **决策**：ESP32-S3 BLE 控制器 → **NimBLE host** → **IDF 自带 `esp_hid` 的 device 侧**；HID 服务由 `CONFIG_BT_NIMBLE_HID_SERVICE` + `esp_hid` 自动建立，**本仓库没有一行手写 GATT**。真实 API 是 `esp_hidd_dev_init()` 与 `esp_hidd_dev_input_set(dev, 0, 1, buf, 8)`（v5.4.4 里 `esp_hid_device_init` 一类名字并不存在，写文档时别用错）。`firmware/main/CMakeLists.txt` 的 `REQUIRES` 增加 `bt` 与 `esp_hid`——都是 IDF 内建组件，仍满足 ADR-009 的「无 managed component」。`firmware/sdkconfig.defaults` 只开 BLE（`BT_ENABLED` / `BT_NIMBLE_ENABLED` / `BT_CONTROLLER_ENABLED` / `BT_NIMBLE_HID_SERVICE` / 角色 / 配对 / `MAX_CONNECTIONS=1` / 软共存），不含 Bluedroid 与 Classic。
- **后果**：
  - 正面：没有手写 GATT 的维护成本与协议风险；NimBLE 体积小，给对时/天气留出 RAM；配对方式沿用 IDF 例程（设备显示 6 位码）。
  - 负面：只能单连接（`MAX_CONNECTIONS=1`），多主机切换不支持；升级 IDF 时要跟着核对 `esp_hid` 的 device 侧 API 是否变动。
  - 依赖风险：`esp_hid` 的 NimBLE device 侧由 IDF 维护（`src/nimble_hidd.c`），不是本项目代码——出问题要按 IDF 版本查，不是查我们的仓库。
- **假设与推翻成本**：假设「单主机 + 无经典蓝牙 + 不需要自定义 GATT」足够。若要做多设备切换或自定义报告（例如多媒体键、Consumer page），改 `hid_kb_ble.c`（连接管理 / 报告描述符）、`sdkconfig.defaults` 蓝牙段、[ble-keyboard.md](ble-keyboard.md) §2/§3，并新增 ADR。

---

## 假设项汇总（一条假设对应一处必改文件）

| 假设 | 影响面 | 被推翻时改哪里 |
| --- | --- | --- |
| 板型为 ESP32-S3-DevKitC-1 (N16R8) | 引脚、flash、能否启动 | `firmware/main/board_config.h`、[pinmap.md](pinmap.md)、`firmware/sdkconfig.defaults`、ADR-006 |
| 内部 SRAM 够用、不开 PSRAM | 内存分配策略 | `firmware/sdkconfig.defaults`、ADR-007、[toolchain.md](toolchain.md) |
| 心知 v3 契约在本项目周期内不破坏性变更 | 天气解析与 mock | [api-contract.md](api-contract.md)、weather 模块、`weather_mock.py`、`contract_test.py`、ADR-004 |
| 时间接口由本项目自建、默认地址为本地 mock | 对时路径 | [api-contract.md](api-contract.md)、time 模块、`time_mock.py`、ADR-003 |
| 团队靠脚本构建而非 IDE | 全部构建入口 | `scripts/*.ps1`、`AGENTS.md` ③④、[toolchain.md](toolchain.md)、ADR-001 |
| 硬件到货前不做屏/键驱动 | 接口签名与 V4 进度 | `firmware/main/` 接口、[architecture.md](architecture.md)、ADR-005 |
| NimBLE + esp_hid 足够（单主机、无 Classic、无自定义 GATT） | BLE 键盘实现与配对体验 | [ble-keyboard.md](ble-keyboard.md)、`hid_kb_ble.c`、`sdkconfig.defaults` 蓝牙段、ADR-011 |
| 大部分时间当钟、偶尔当小键盘 → 输入模式自动仲裁而非手动开关 | 交互逻辑与切换日志 | `main.c` 仲裁点、[ble-keyboard.md](ble-keyboard.md) §5、ADR-010 |
