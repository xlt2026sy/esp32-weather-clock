# 架构：五子系统映射与固件分层

本文回答两个问题：**这个仓库靠什么让一个零上下文的人或 agent 做对事**（五子系统），以及**固件内部怎么分层、每层不做什么**（模块边界）。

## 1. 五个子系统在本项目的落点

工程上用五个子系统描述「一个项目能不能被别人接手」。本项目把**接口契约**单独列为第五个子系统，理由是它同时约束固件、mock 与文档三方，是三条并行执行线上唯一的对齐物——没有它，其余四个子系统都会悄悄漂移。

| 子系统 | 解决的问题 | 本项目的落点 | 合格判据 |
| --- | --- | --- | --- |
| **指令** | 新会话不知道规矩怎么办 | [AGENTS.md](../AGENTS.md)、[README.md](../README.md) | 没读过项目的人 10 分钟内能跑出 V1 结论 |
| **状态** | 现在到哪儿、下一步是什么 | [PROGRESS.md](../PROGRESS.md) | 每一行状态都能用「命令 + 退出码」点验，没有形容词 |
| **环境** | 同一份代码在任何机器上构建结果一致 | [docs/toolchain.md](toolchain.md)、`scripts/bootstrap.ps1` `build.ps1` `flash.ps1` `monitor.ps1`、`.devcontainer/` | 换机器时只需要重设三处外部输入：`C:\Espressif`、COMx、WiFi 凭据 |
| **反馈** | 改完到底对不对 | [docs/verification.md](verification.md)、`scripts/verify.ps1`、`tools/mock_server/contract_test.py` | V1 能在 10 秒内跑完并给出 PASS/FAIL |
| **契约** | 三方并行时靠什么对齐 | [docs/api-contract.md](api-contract.md)、[docs/pinmap.md](pinmap.md)、`firmware/main/board_config.h` | 字段级无歧义，且能被单测（contract_test）复现 |

配套约定：
- 五子系统里任何一处改动，都要在同一次会话里回写对应文件——**文档不是交付物之外的产物，它就是交付物**。
- 契约类文件（api-contract / pinmap / board_config.h）只允许「文档先改，代码后改」，反向操作视为违约（见 AGENTS.md ④ 第 5 条）。

## 2. 固件分层

一个入口、六个模块，依赖方向单向朝下，禁止环状依赖：

```text
            ┌──────────────────────────────────────────┐
            │ app_main  ——  只做编排，不做业务实现     │
            │ 启动顺序 · 周期调度 · 模块间数据搬运     │
            └───┬───────┬─────────┬────────┬─────┬────┘
                │       │         │        │     │
        ┌───────▼──┐ ┌──▼─────┐ ┌─▼──────┐ ┌▼────┐ ▼
        │  net     │ │ time   │ │ weather│ │ ui  │ input / hid
        │ WiFi STA │ │ 对时   │ │ 心知v3 │ │显示 │ 键盘 / BLE
        │ 重连     │ │系统时间│ │ 缓存   │ │stub │ stub
        └──────────┘ └────────┘ └────────┘ └─────┘
             ▲           ▲          ▲
             └───────────┴──────────┴──── board_config.h（引脚与板级常量，无逻辑）
```

概念模块 ↔ 实际文件（本轮骨架已按此落地，文件名不要自行改）：

| 概念名 | 实际文件 | 说明 |
| --- | --- | --- |
| app_main（编排） | `firmware/main/main.c` | 启动顺序、周期 tick、模块间数据搬运 |
| net | `app_wifi.c` / `app_wifi.h` | WiFi STA 连接与重连 |
| time | `time_source.c` / `time_source.h` | HTTP 时间源 + SNTP 兜底（未配置 base URL 时纯 SNTP；本轮无 DS3231 代码） |
| weather | `weather.c` / `weather.h` | 心知 v3 拉取与解析；无 key 时用内置 mock |
| ui（显示） | `display.c` / `display.h` + `display_stub.c` | 接口 + stub 实现 |
| input（键盘） | `keypad.c` / `keypad.h` + `keypad_gpio.c` | 真实 GPIO 扫描（行输出/列输入上拉，20ms + 3 轮消抖）；键值到 HID 的链路由 `hid_kb.c` 真实实现；实物引脚待核对 |
| hid | `hid_kb.c`（362 行：键映射 / 报告 / ASCII 表 / 丢弃限速）+ `hid_kb_ble.c`（471 行：NimBLE 传输层）+ `hid_kb_internal.h`（46 行：内部接口） | BLE HID 键盘，**已是真实现**；细节见 [ble-keyboard.md](ble-keyboard.md) |
| 状态 | `clock_state.c` / `clock_state.h` | 当前时间、天气、页面等共享状态 |
| 板级常量 | `board_config.h` | 引脚与板级常量的唯一定义处 |
| 应用配置 | `app_config.h` | 时区、刷新周期、Kconfig 映射 |

规则：
1. **只有 `app_main` 允许横向调用多个模块**；模块之间要交换数据，由 `app_main` 传参或经事件/队列，不允许 ui 直接回调 weather。
2. **模块私有实现不外泄**：跨模块只认头文件里的接口，业务代码不 include 别人的内部头。
3. **板级常量唯一来源**是 `firmware/main/board_config.h`（引脚、SPI/I2C 端口号、段码映射表位置）。任何模块不得自写 GPIO 号。
4. **本轮 ui 与 input 只有接口 + stub**：接口签名先冻结，实现留空返回。这样业务代码今天就能写完并编译，硬件到位只换实现。

## 3. 各模块职责与「不做的事」

下表用概念名，与文件的对应关系见 §2 的映射表。

| 模块 | 职责（做什么） | 明确不做的事 |
| --- | --- | --- |
| `app_main` | 初始化顺序、周期调度、把 time/weather 的结果推给 ui、把 input 事件分派给 ui 或 hid | 不解析 JSON、不拼 URL、不写任何寄存器、不阻塞在对时上 |
| `net` | WiFi STA 连接、断线重连、把「联网/断网」作为事件抛给上层 | 不决定何时对时、不解析业务报文、不打印轮询日志 |
| `time` | 对时策略：**配置了 base URL 才先调 HTTP 时间源**（3000ms 超时），失败回落 SNTP；`CONFIG_APP_TIME_BASE_URL` 默认留空，此时**一个 HTTP 请求都不发、直接走 SNTP**（日志 `时间源：仅 SNTP（未配置 HTTP 时间源）`）；成功后设置系统时间；**本轮没有 DS3231 读写代码**，RTC 属下一轮（见 PROGRESS.md 下一步） | 不做显示、不发除时间接口与 SNTP 之外的请求、不在失败时阻塞启动流程 |
| `weather` | 按心知 v3 契约拼 URL、HTTPS GET、解析天气与生活指数、缓存上次成功值；Kconfig 无 key 时走 mock | 不做单位换算以外的业务判断、不直接刷新屏、不重试到拖垮主循环（失败就留旧值标「离线」） |
| `ui` | 把「今天要显示什么」翻译成段码/帧，驱动 MAX7219 的抽象（本轮 stub） | 不访问网络、不解析 JSON、不 sleep 等待 IO、不读键盘 |
| `input` | 键盘扫描、去抖、生成键值事件（本轮 stub） | 不直接改显示内容、不发网络请求、不在扫描里做长耗时延时 |
| `hid` | BLE HID 键盘：NimBLE host + IDF `esp_hid` device 侧建连接与 HID 服务（零手写 GATT）、把键值转成 8 字节报告（Report ID=1，按下 → 8ms → 释放）、维护「主机是否已连」这一个判据 | 不存业务状态、不决定显示内容、不在未连接时阻塞其它模块、不做长按重复与设备侧组合键 |
| `board_config.h` | 引脚与板级常量的唯一定义处 | 不含任何函数与逻辑 |

## 4. 运行时数据流

**启动（一次性，串行）**
`nvs 初始化 → net 连 WiFi → time 对时（配了 HTTP 才走 HTTP，失败则 SNTP；默认未配置则直接 SNTP）→ weather 首次拉取 → display 首屏 → keypad 就绪 → hid_kb 等待连接`

本轮跳过 RTC 校准：`time_source.c` 里没有 DS3231 代码。

**周期（并发，互不阻塞）**
- 时间：系统时间自行走字；对时按配置周期重试，失败只记日志不重启。DS3231 周期回写与 RTC 校准随 RTC 代码在下一轮补。
- 天气：按 Kconfig 里的刷新周期拉取；失败保留上次成功值并标记「离线」。**刷新周期不写死在代码里**，改周期只改 `firmware/sdkconfig.defaults`。
- 显示：ui 按自身节拍刷新，网络是否可用都不应导致黑屏。

**事件**
- 按键：`input` 产生键值 → **`main.c:243 input_dispatch_key()` 是唯一仲裁点**（唯一调用点 `main.c:277`）→ 判据 `hid_kb_is_connected()`：主机已连接则走 HID 发到主机，断开/未连/蓝牙没起来则回本机设置。上报失败一次即回退本机并 WARN，不重试不阻塞（ADR-010）。
- 断网/联网：`net` 抛事件 → `app_main` 触发重新对时与天气刷新。

**并发硬约束**：ISR 只置标志或投递队列；HTTP、I2C、SPI、printf、动态内存全部在任务上下文（AGENTS.md ④ 第 3 条）。

## 5. 与外部契约的边界

| 边界 | 固件侧必须遵守 | 越界的后果 |
| --- | --- | --- |
| 时间接口 | 字段与错误码只认 [docs/api-contract.md](api-contract.md)；`X-Device-Id` 为 16 位小写 hex、`X-Device-Ts` 为 UNIX 秒；`sig = lower_hex(HMAC-SHA256(device_key, ASCII(str(unix_ms))))`，设备侧是否强制校验以契约 1.4 为准（本轮为可选），但无论是否校验都要打印 `source` 与 sig 前 8 位；超时 3000ms | 自己发明字段 → mock 与固件各说各话，契约单测挡不住线上问题 |
| 心知天气 | 原样使用官方 v3 字段（`results[].now.text/code/temperature`、`results[].suggestion[].type/brief/details`）；`results` 为空视为失败 | 改名或聚合字段 → 换城市/换语言时静默解析错误 |
| 引脚 | `board_config.h` 与 [docs/pinmap.md](pinmap.md) 逐行一致，改一处必须同一次提交改另一处 | 实物接线与代码不符 → 上电即黑屏或外设不响应，且极难定位 |
| 密钥 | 只经 Kconfig 注入，仓库内不出现真实值 | 一旦入库等于永久泄露（历史记录清不掉） |

## 6. 本轮明确不存在的部分

- 没有 MAX7219 显示驱动（`display_stub.c` 只往串口打格式化内容），也没有具体显示排版。**注意：4x4 GPIO 扫描（`keypad_gpio.c`）与 BLE HID 键盘都不是 stub**，它们是真实现，只是尚未上板验证，见 [ble-keyboard.md](ble-keyboard.md)。
- 没有 DS3231 RTC 代码：本轮时间路径只有「HTTP → SNTP」的系统时间，掉电保持留待下一轮。
- 没有 OTA、没有 MQTT、没有云端账号体系；不做多设备管理。
- 不使用 PSRAM，不做 16MB 分区表定制，flash 一律按 8MB 配（见 [docs/decisions.md](decisions.md) ADR-007）。
- 没有硬件在环测试环境；V4 全靠人工检查表（见 [docs/verification.md](verification.md)）。
