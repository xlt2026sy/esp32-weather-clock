# ESP32-S3 天气时钟 · 双路对时 + BLE 键盘

> 一个能长期摆在桌上的桌面时钟：WiFi 对时、8 位 7 段显示天气与时间；连上电脑/手机就自动变成 **BLE HID 键盘**，断开又安静地变回时钟。

**核心技术栈**：ESP-IDF v5.4.4 · FreeRTOS · WiFi STA · BLE (NimBLE + `esp_hid`) · HTTP + SNTP · C

<p align="center">
  <img src="docs/images/schematic.png" width="49%" alt="原理图">
  <img src="docs/images/pcb.png" width="49%" alt="PCB">
</p>

---

## 两个重点功能

### ① 网络对时：开机即校准，断网自动恢复，不卡启动

```text
上电 ──► app_main 立即返回主循环（不等网络）
           │
           └─► time_sync 任务（常驻）
                 ├─ WiFi 未连：每 5s 探测，连上立刻对时
                 ├─ 对时成功：写入系统时间 + 走时基准，6h 后复核
                 └─ 失败：10s 后重试（SNTP 持续后台轮询）
```

- **两级时间源**：默认走公网 SNTP（阿里云 NTP + pool.ntp.org）；配置了自建 HTTP 时间接口则优先 HTTP，3 秒超时或非 200 立即回落 SNTP。
- **不卡启动**：对时是独立任务，`app_main` 直接进 1 秒 tick 循环；未同步时显示 `--:--`，同步后自动切到真实时间。
- **本地照走**：走时用 `esp_timer` + 基准时刻推算（[clock_state.c](firmware/main/clock_state.c)），网络断了时钟继续走。
- **WiFi 断线重连**：指数退避 **1 → 2 → 4 → 8 → 16 → 32 秒**，封顶 32s；连上后重置退避与计数。

关键代码：[time_source.c](firmware/main/time_source.c) · [app_wifi.c](firmware/main/app_wifi.c) · [clock_state.c](firmware/main/clock_state.c)

### ② 蓝牙键入：免驱 HID 键盘，16 键三层

- **不写协议栈**：BLE 控制器 → NimBLE host → IDF 自带 `esp_hid` device 侧；HID 服务 `0x1812`、GATT、CCCD 全由库生成，**零手写 GATT**。
- **标准 8 字节 boot keyboard 报告**：`byte0` 修饰键位图，`byte1` 保留 0，`byte2..7` 最多 6 个 Usage ID；Report ID = 1。
- **每次按键两帧**：按下帧 → 8ms → 全零释放帧，避免主机当成长按或合并丢键。
- **16 键三层**：数字/编辑 → 符号/方向 → 字母（15 槽 × 2 页，`D` 是唯一导航键，两页恰好覆盖 a..z）。
- **自动仲裁**：主机连上 → 按键发 HID；断开/未连/蓝牙起不来 → 自动回本机（改时状态机，当前为占位）；发送失败一次即回退，不重试不阻塞。
- **蓝牙坏了不影响时钟**：HID 初始化失败只 WARN，对时与显示照常。

```text
按键事件 ─► input_dispatch_key()（唯一仲裁点）
              ├─ 未连接 ─► 本机处理
              └─ 已连接 ─► hid_kb_send_keypad_key()
                            ├─ 'D'：切层/翻页（不发报告）
                            └─ 查层表 ─► 帧1 按下 ─ 8ms ─ 帧2 释放
```

关键代码：[hid_kb.c](firmware/main/hid_kb.c) · [hid_kb_ble.c](firmware/main/hid_kb_ble.c) · 设计说明：[docs/ble-keyboard.md](docs/ble-keyboard.md) · 原理推导：[docs/hid-principles.md](docs/hid-principles.md)

---

## 系统结构

| 模块 | 文件 | 职责 |
| --- | --- | --- |
| 编排 | `main.c` | 启动顺序、1s tick、输入仲裁、任务创建 |
| 网络 | `app_wifi.c` | STA 连接、事件组、指数退避重连 |
| 时间 | `time_source.c` + `clock_state.c` | HTTP/SNTP 对时、签名校验、走时基准 |
| 天气 | `weather.c` | 心知 v3（HTTPS/证书包），无 key 走 mock |
| 显示 | `display.c` + 后端 | 时钟/天气/消息接口，按变化去重 |
| 输入 | `keypad.c` + `keypad_gpio.c` | 4×4 矩阵扫描（行拉低/列上拉）、3 轮消抖、队列 |
| 蓝牙 | `hid_kb.c` + `hid_kb_ble.c` | 三层键映射、8 字节报告、NimBLE + esp_hid |

## 快速开始

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts/verify.ps1 -Fast     # 静态自检（文件/链接/契约单测）
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts/bootstrap.ps1        # 导出 ESP-IDF v5.4.4 环境
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts/build.ps1            # 编译 esp32s3
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts/flash.ps1 -Port COM5 # 烧录
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts/monitor.ps1 -Port COM5
```

**配置**（`idf.py --project-dir firmware menuconfig`，密钥只走 Kconfig，不入库）：

| 项 | 默认 | 说明 |
| --- | --- | --- |
| `APP_WIFI_SSID/PASSWORD` | 空 | 空 = 完全离线，只打自检日志 |
| `APP_TIME_BASE_URL` | 空 | 空 = 只用 SNTP；填设备可达的 HTTP 地址才走契约 A |
| `APP_WEATHER_KEY` | 空 | 空 = 内置 mock，不联网 |
| `APP_BLE_PASSKEY` | 123456 | 6 位配对码（不是密钥） |

## 验证状态（诚实版）

| 级别 | 内容 | 状态 |
| --- | --- | --- |
| V1 | 静态检查：文件清单、文档链接、契约单测 21 用例 | ✅ PASS |
| V2 | 链接构建 | ⏳ 未完成（沙箱构建受限，待本机 `build.ps1`） |
| V3 | 烧录后串口自检 | ⏳ 硬件未到货 |
| V4 | 上板人工项（配对、按键、屏显） | ⏳ 硬件未到货 |

> 代码层面的完成度与未验证项都记录在 [PROGRESS.md](PROGRESS.md)；验证方法见 [docs/verification.md](docs/verification.md)。**不把“语法通过”当成“能跑”。**

## 目录

```text
firmware/main/       固件源码（11 个 .c + 头文件）
docs/                架构、契约、引脚、BOM、ADR、BLE/ HID 说明
  images/            原理图与 PCB
scripts/             bootstrap / build / flash / monitor / verify
tools/mock_server/   时间源 mock、天气 mock、契约单测
```

## 硬件

- 主控：ESP32-S3-DevKitC-1（N16R8 假设，按 8MB flash 配置，**故意不开 PSRAM**）
- 显示：MAX7219 + 8 位 7 段数码管（SPI）
- 输入：4×4 薄膜矩阵键盘（行输出 / 列上拉）
- 时钟：DS3231（计划项，本轮无代码）
- 板级图纸：见上方原理图与 PCB（嘉立创 EDA 导出）

引脚全部标注“待实物核对”，与 [docs/pinmap.md](docs/pinmap.md) 和 `firmware/main/board_config.h` 必须一致。
