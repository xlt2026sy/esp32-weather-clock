# AGENTS.md — ESP32-S3 天气时钟摆件：工程行动手册

> 新会话第一件事：读完本文件 + `PROGRESS.md`（当前状态与下一步），再按 ⑤ 的索引按需展开。
> 本文件只约束「必须怎么做」，实现细节在 `docs/` 里；两者冲突时以本文件与 `docs/api-contract.md` 为准，并当天回写修正。
> 术语统一：**时间源** = 自建阿里云 HTTP 接口；**SNTP 兜底** = 时间源失败后的回落路径；**契约** = `docs/api-contract.md` 里冻结的字段集合。

## ① 项目概览与目的

**一句话**：ESP32-S3 桌面天气时钟摆件——WiFi 连自建阿里云 HTTP 时间源对时（失败回落 SNTP），调心知天气取实时天气与生活指数，4x4 矩阵键盘作输入、MAX7219 驱动 8 位 7 段数码管显示，可切成 BLE HID 键盘连 PC/手机，最后装进亚克力层叠外壳。

**目的**：做一个能长期摆在书桌上、断电重连后不用人工干预的物件。所以真正的硬需求是**对时可靠、断网可降级、无云也能跑**（心知 key 缺失时走 mock），而不是 UI 炫技。判断一个改动值不值得做，用这三条过一遍：断网了还能走时吗？密钥泄露面变大吗？换一块新板子还能起得来吗？

**数据流**（设备与四类外部对象的全部关系，没有第五条）：

```text
                        ┌──────────────────────────────────────────────┐
                        │                ESP32-S3 (N16R8)              │
                        │  app_main 编排：net → time → weather → ui     │
                        └──┬─────────────┬──────────────┬───────────┬──┘
      HTTP GET /api/v1/time│             │I2C 8/9       │HTTPS      │BLE HID（键盘）
   ┌───────────────────────┘             │              │           └──────────────────┐
   ▼                                     ▼              ▼                              ▼
[阿里云 ECS 时间源]                [DS3231 计划项]   [心知天气 v3]                    [PC / 手机]
 X-Device-Id / X-Device-Ts          本轮无代码  api.seniverse.com               HID over GATT
 200: unix_ms/tz/source/sig                       /v3/weather/now.json             （键盘角色）
 失败（3s 超时或非 200）→ SNTP 兜底                /v3/life/suggestion.json
```

| 外部对象 | 方向 | 协议 / 端点 | 失败时怎么办 |
| --- | --- | --- | --- |
| 阿里云时间源 | 设备 → 云 → 设备 | HTTP GET `{base}/api/v1/time`；`CONFIG_APP_TIME_BASE_URL` **默认留空 = 一个 HTTP 请求都不发，直接用 SNTP**；填了才走 HTTP（形如 `http://<PC 局域网 IP>:8080`，mock 默认端口 8080） | 3000ms 超时或非 200 → 立即回落 SNTP，不重试阻塞启动；留空时启动日志打印 `时间源：仅 SNTP（未配置 HTTP 时间源）` |
| 心知天气 v3 | 设备 → 云 → 设备 | HTTPS GET `/v3/weather/now.json`、`/v3/life/suggestion.json` | 保留上次成功值并标注「离线」；无 key 时用 mock |
| BLE HID 主机 | 双向 | BLE HID over GATT（设备作输入设备，NimBLE + IDF `esp_hid`，Report ID=1，8 字节 boot keyboard） | 已连接时按键自动走主机；未连接/断开/蓝牙没起来则自动回本机设置（ADR-010，日志 `输入态：…`）；键盘功能单独禁用，不影响对时与显示 |
| DS3231 RTC（**计划项**） | — | I2C，SDA=GPIO8 / SCL=GPIO9 | **本轮无代码**，下一轮接入；接入后读写失败降级为「仅系统时间」、串口告警不重启（口径见 [docs/architecture.md](docs/architecture.md) 与 PROGRESS #13） |

## ② 技术栈与版本锁定

| 项 | 锁定值 | 证据 / 说明 |
| --- | --- | --- |
| 框架 | **ESP-IDF v5.4.4** | `C:\Espressif\frameworks\esp-idf-v5.4.4`；`components/esp_common/include/esp_idf_version.h` 实测 MAJOR 5 / MINOR 4 / PATCH 4 |
| target | **esp32s3** | 所有命令带 `--project-dir firmware`，默认 target 由 `sdkconfig.defaults` 与构建脚本共同保证 |
| 工程根 | **firmware/** | 不在仓库根放 `CMakeLists.txt`，避免与文档/脚本混层 |
| 构建用 Python | `C:\Espressif\python_env\idf5.4_py3.11_env`（**3.11.2**） | 成功标志：`$env:IDF_PYTHON_ENV_PATH` 等于该路径 |
| 引导用 Python | `C:\Espressif\tools\idf-python\3.11.2\python.exe` | 必须先放 `PATH` 最前；系统 Python 实测 3.13.16，直接拿它跑会失败 |
| Xtensa 工具链 | `C:\Espressif\tools\xtensa-esp-elf\esp-14.2.0_20260121` | 由 `export.ps1` 自动入 `PATH`，不要手写进脚本 |
| 构建工具 | `C:\Espressif\tools` 下的 cmake / ninja / ccache / idf-exe（1.0.3） | 同上，由 export 提供 |
| Flash | **8MB 配置** | 板子标称 N16R8（16MB flash + 8MB PSRAM），本项目保守按 8MB 配，兼容未到货板子 |
| PSRAM | **故意关闭** | 本轮不需要；乱开会在非 R8 板子上起不来 |
| 依赖方式 | **无 managed components** | 严禁 `idf_component.yml`；只用 IDF 自带组件（esp_http_client / esp_wifi / nvs_flash / **bt** / **esp_hid** / driver / mbedtls / json） |
| 屏与键盘 | 屏：接口 + stub；键盘：HID + 扫描都已实现（未上板） | MAX7219 只有接口 + stub（`display_stub.c`）；4x4 扫描后端为真 GPIO 扫描（`keypad_gpio.c`，未上板验证）；BLE HID 键盘为真实现（NimBLE + esp_hid，见 [docs/ble-keyboard.md](docs/ble-keyboard.md)） |
| BLE | 控制器 → NimBLE host → IDF `esp_hid` device 侧 | 零手写 GATT；`REQUIRES bt, esp_hid`（均为 IDF 内建，无 managed component）；不用 Bluedroid/Classic（ADR-011） |
| 时间源地址 | `CONFIG_APP_TIME_BASE_URL`，**默认空字符串**（`Kconfig.projbuild:17 default ""`，kconfgen 产出 `#define CONFIG_APP_TIME_BASE_URL ""`） | 默认**完全不发 HTTP，只用 SNTP**；要连自建服务或本地 mock，必须填**设备可达**地址（例 `http://192.168.1.20:8080`，即你 PC 的局域网 IP）——**设备上的 127.0.0.1 是 ESP32 自己**，填它必然连不上；`127.0.0.1` 只作为 [docs/api-contract.md](docs/api-contract.md) 的示例形态出现，不是默认值 |
| 业务密钥 | Kconfig 注入 | 设备密钥、心知 key 只走 `idf.py menuconfig` → Kconfig，绝不写入源文件 |

版本锁定的唯一含义：**本仓库只对 v5.4.4 的构建结果负责**。升级 = 全团队一起升 + 更新 `docs/toolchain.md` 与 `.devcontainer/devcontainer.json` 的镜像 tag + 回归 V1..V3，禁止个人本地先升。

## ③ 首次运行命令（逐条可复制）

前提：Windows + PowerShell（5.1 或 7）；当前目录 = 仓库根 `esp32-weather-clock`；脚本会自己处理 IDF 环境，**不要在别的窗口手工 export 后指望长期有效**（每个脚本都是独立进程）。

```powershell
# 0. 静态自检：不编译，只查文件、文档链接、契约单测（约 10 秒）
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts/verify.ps1 -Fast

# 1. 导出 IDF 环境（幂等，可反复执行）：打印 IDF_PATH 与 idf.py 绝对路径
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts/bootstrap.ps1
#    期望关键行：IDF_PYTHON_ENV_PATH = C:\Espressif\python_env\idf5.4_py3.11_env

# 2. 构建（默认 -Target esp32s3）
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts/build.ps1

# 3. 烧录（先把 COMx 换成你的端口，例：COM5）
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts/flash.ps1 -Port COM5

# 4. 串口看日志，Ctrl+] 退出
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts/monitor.ps1 -Port COM5
```

**解释器说明**：本机 `Get-Command pwsh` 为空——只有 Windows PowerShell 5.1（`powershell.exe`，实测 5.1.26100）可用，所以上面的命令一律写 `powershell`；以后装了 7 就把 `powershell` 换成 `pwsh`。

**`-ExecutionPolicy Bypass` 不能省**：本机 CurrentUser 策略是 `RemoteSigned`，脚本没有 MOTW，`Unblock-File` 也不管用；漏掉它就会看到 `is not digitally signed`（见 `docs/toolchain.md` 坑 2）。脚本内部的 `Set-ExecutionPolicy -Scope Process` 只能救它自己那个进程，救不了「脚本还没起来」这一步。

**COMx 怎么确定**：设备管理器 → 「端口 (COM 和 LPT)」→ 找 USB-SERIAL CH340 / Silicon Labs CP210x 之类。分不清就插拔一次看哪个端口出现/消失。没出现端口时按顺序排查：换一根**数据线**（很多线只供电）→ 换 USB 口 → 装 CP210x 或 CH343 驱动 → 确认板子没被别的程序（另一个 monitor、串口助手）占用。

**完整门禁**（不烧录，但含编译）：`powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts/verify.ps1` 会跑 V1 + V2，退出码 0 才算这一轮可交付。

## ④ 不可违反的硬约束

1. **密钥绝不入库，只走 Kconfig**。设备密钥（HMAC-SHA256 的 key）与心知 key 一律通过 `idf.py --project-dir firmware menuconfig` 或本地 `sdkconfig` 注入；仓库里只允许出现 Kconfig 定义、空默认值和占位说明。
2. **禁止 `idf_component.yml` / managed components**。本轮依赖全部用 IDF 自带组件；需要新库先改 `docs/decisions.md` 加 ADR，再动代码。
3. **禁止在 ISR 内做耗时操作**。ISR 只允许置标志、投递队列（`xQueueSendFromISR` / task notify）；I2C、SPI、HTTP、printf、动态内存一率留到任务上下文。
4. **显示与键盘只经接口访问**。业务代码只能调 `ui_*` / `input_*` 接口；禁止在业务逻辑里直接写 MAX7219 寄存器、直接读键盘 GPIO 行。
5. **改契约先改 `docs/api-contract.md`**。顺序固定：先改文档 → 再改 `tools/mock_server/*.py` 与 `contract_test.py` → 最后改固件。反向操作（先改固件再补文档）视为违约。
6. **每次会话结束前必须更新 `PROGRESS.md`**：状态表（做完/在做/阻塞）、下一步 3–6 条、新踩的坑。没跑过的验证一律写「未验证」，不许写「应该没问题」。
7. **不手改 `firmware/sdkconfig`，只改 `firmware/sdkconfig.defaults`**。`sdkconfig` 是生成物且已 gitignore；手改的结果在别人机器上直接丢失。
8. **构建必须走 `scripts/*.ps1`，不手工 export**。八个坑里（见 `docs/toolchain.md` 第 3 节）：坑 1–4（Python 3.11 / 执行策略 / `export.ps1` 临时签名 / 全角路径下的 kconfgen）已由 `bootstrap.ps1` 处理；坑 5（全角路径下的 ccache/ninja）需构建前自行设 `$env:CCACHE_DISABLE='1'`；坑 6–8（沙箱下 ninja 死锁 / xtensa gcc 真实路径 / `esp_bt.h` 复用 esp32c3）是查问题时用的，不影响日常构建。绕过脚本等于自找失败。
9. **target 固定 esp32s3、flash 按 8MB、不开 PSRAM**。除非有实物证据推翻板型假设（见 `docs/decisions.md` ADR-006/ADR-007）。
10. **不引入第二个时间源或第二个天气源**，也不做 OTA / MQTT。时间路径只有「HTTP 时间源 → SNTP 兜底」；天气只有心知 v3 一个契约。
11. **门禁不可跳级**：V1 不过不进 V2，V2 不过不烧录，V3 不过不提 V4 人工项。验证分级见 ⑥。

## ⑤ 文档索引（相对路径，链接目标必须真实存在——`verify.ps1` 的 V1(2) 会检查）

| 文档 | 内容 | 归属 |
| --- | --- | --- |
| [docs/architecture.md](docs/architecture.md) | 五子系统在本项目的映射、固件分层与各模块职责/不做的事 | 子代理 A |
| [docs/toolchain.md](docs/toolchain.md) | 为什么钉 v5.4.4、环境与工具链八坑成因与修复、容器与原生的二选一 | 子代理 A |
| [docs/decisions.md](docs/decisions.md) | ADR：背景/决策/后果，含全部假设项及「被推翻时改哪里」 | 子代理 A |
| [docs/verification.md](docs/verification.md) | V1–V4 怎么跑、失败先看哪里、当前 PENDING 与原因 | 子代理 A |
| [docs/api-contract.md](docs/api-contract.md) | **权威契约**：时间接口字段/签名/错误码 + 心知天气 v3 原样契约 | 子代理 C |
| [docs/pinmap.md](docs/pinmap.md) | 引脚表（须与 `firmware/main/board_config.h` 逐行一致，全部「待实物核对」） | 子代理 B |
| [docs/bom-and-enclosure.md](docs/bom-and-enclosure.md) | 元件 BOM 与亚克力层叠外壳尺寸/叠层顺序 | 子代理 B |
| [README.md](README.md) | 对外说明：这是什么、怎么跑、目录结构 | 子代理 A |
| [docs/ble-keyboard.md](docs/ble-keyboard.md) | BLE HID 键盘：两层结构、报告格式、4×4 三层键映射表、输入模式自动仲裁、已知限制 | 子代理 A |
| [docs/hid-principles.md](docs/hid-principles.md) | HID 原理：Usage ID/报告快照模型、按下+松开两帧的成因、三层映射推导、16 键装 26 字母的约束推导 | 子代理 A |
| [PROGRESS.md](PROGRESS.md) | 当前状态、下一步、已知坑（**每次会话都要读写**） | 子代理 A |

注：`docs/api-contract.md` 与 `docs/pinmap.md`、`docs/bom-and-enclosure.md` 由并行执行体交付；若某次 `verify.ps1 -Fast` 报这三条链接缺失，那是「负责方尚未落地」，不是链接写错——不要删链接，去催对应执行体。

## ⑥ 反馈子系统：验证分级 V1 → V4

分级的意义：**越便宜的检查越靠前**，让失败在最便宜的一层暴露。人工硬件项放最后，且必须由 V3 的串口证据做前提。

| 级别 | 查什么 | 命令原文 | 通过标准 | 失败先看哪里 |
| --- | --- | --- | --- | --- |
| **V1** 静态/文档 + 契约单测 | 必需文件清单、AGENTS.md 相对链接、契约单测 | `powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts/verify.ps1 -Fast` | 3 个子项全 PASS，退出码 0 | 缺文件 → 看脚本打印的清单差集；链接缺失 → 本文件 ⑤；单测失败 → `tools/mock_server/contract_test.py` 与 `docs/api-contract.md` |
| **V2** 编译 | `idf.py -B build build` 全链路 | `powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts/build.ps1`（等价 `powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts/verify.ps1` 的第二段） | 退出码 0，`firmware/build/` 下生成 `*.bin`，无 error（warning 需在 PROGRESS.md 记账） | 先跑 `bootstrap.ps1` 看 `IDF_PYTHON_ENV_PATH` 是否 3.11；再排除 `firmware/sdkconfig` 陈旧（删掉重生成） |
| **V3** 烧录后串口自检 | 启动是否干净、各子系统初始化是否按序、有没有 panic | `powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts/flash.ps1 -Port COMx` 后 `powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts/monitor.ps1 -Port COMx` | 115200 波特率下看到启动横幅、`net/time/weather/ui/input/hid` 初始化行（标签以实际代码为准）、**无 Guru Meditation / backtrace / reboot 循环**；断网环境下出现 SNTP 兜底日志 | 复位循环 → 先查供电与 8MB flash 配置；无日志 → 查 COMx 与波特率；连不上 WiFi → 查 SSID/密码是否从 Kconfig 正确注入 |
| **V4** 硬件在环人工项 | 屏显、键盘、RTC 掉电保持、BLE 连接、外壳装配 | 无脚本，按 `docs/verification.md` 的人工检查表逐项打勾 | 每项都有「看到什么 = 通过」的书面证据（照片或串口回读），未做到写 PENDING | 见 `docs/verification.md` 「V4 人工检查表」与 `docs/pinmap.md` |

**当前状态**：**V1 已 PASS**（`verify.ps1 -Fast` 在 Windows PowerShell 5.1.26100 下 exit 0，PASS=3 / FAIL=0 / PENDING=0：文件 24/24、AGENTS.md 链接 **11/11**（含 docs/ble-keyboard.md、docs/hid-principles.md）、契约单测 21 用例）；**V2 进行中**（ccache/ninja 崩溃见 `docs/toolchain.md` 坑 5，当前由用户执行，退出码待回贴）；**V3/V4 PENDING**（硬件未到货；V4 含 6 项蓝牙专项 V4-B，清单见 [docs/verification.md](docs/verification.md)）。
