# BLE HID 键盘：结构、键映射与输入仲裁

本文是**已落地实现**的说明书（不是计划）：BLE HID 键盘已经在 `firmware/main/` 里跑通编译（语法面 + 配置面已验证），文档与代码不一致时以代码为准并当天回写本文。

## 1. 两层结构

| 文件 | 行数 | 职责 | 不做什么 |
| --- | --- | --- | --- |
| `hid_kb.c` | 362 | 报告组装、ASCII → HID Usage 表、4x4 三层键映射、层/页状态、未连接丢弃计数与限速日志、`hid_kb_is_connected()` | 不碰 NimBLE API、不建连接、不管广播 |
| `hid_kb_ble.c` | 471 | BLE 传输层：控制器 + NimBLE host 初始化、HID device 注册、广播/连接/配对/断连事件、`esp_hidd_dev_input_set` 发报告 | 不做键值翻译、不决定发什么、不阻塞调用者 |
| `hid_kb_internal.h` | 46 | 两层之间的内部接口（送报告等），不对外暴露 | 不对外提供业务 API |

对外只暴露 `hid_kb.h`（79 行）：`hid_kb_init()` / `hid_kb_deinit()` / `hid_kb_is_connected()` / `hid_kb_send_keypad_key()` / `hid_kb_send_char()` / `hid_kb_lookup_ascii()`。

## 2. 技术栈：控制器 → NimBLE host → IDF 自带 esp_hid（零手写 GATT）

- 链路：**ESP32-S3 BLE 控制器** → **NimBLE host** → **IDF 自带 `esp_hid` 的 device 侧**。GATT 与 HID 服务由 `esp_hid` + NimBLE 的 HID service（`CONFIG_BT_NIMBLE_HID_SERVICE`）自己建，**本仓库没有一行手写 GATT**。
- 真实 API（v5.4.4 下存在，别写错名字）：`esp_hidd_dev_init()` 注册设备、`esp_hidd_dev_input_set(dev, 0, 1, buf, 8)` 发输入报告。`esp_hid_device_init` / `esp_hid_device_input_set` 这类名字在 v5.4.4 里**不存在**。
- 组件：`firmware/main/CMakeLists.txt` 的 `REQUIRES` 增加 `bt` 与 `esp_hid`，二者都是 IDF 内建组件——仍然满足「无 managed component / 禁 `idf_component.yml`」。
- 为什么 NimBLE 不用 Bluedroid：S3 本身没有 BR/EDR（不存在经典蓝牙），本项目只要 BLE HID；NimBLE 只做 BLE，RAM/flash 占用明显更小，Bluedroid 是 dual-mode 栈，白养一半。
- `firmware/sdkconfig.defaults` 的蓝牙段（第 36–61 行，每行都有注释）：`BT_ENABLED`、`BT_NIMBLE_ENABLED`、`BT_CONTROLLER_ENABLED`、`BT_NIMBLE_HID_SERVICE`、`BT_NIMBLE_ROLE_PERIPHERAL`、`BT_NIMBLE_ROLE_BROADCASTER`、`BT_NIMBLE_SECURITY_ENABLE`、`BT_NIMBLE_SM_SC`、`BT_NIMBLE_SM_LEGACY`、`BT_NIMBLE_NVS_PERSIST`、`BT_NIMBLE_MAX_CONNECTIONS=1`、`ESP_COEX_SW_COEXIST_ENABLE`。**没有** Bluedroid、**没有** Classic。

## 3. 报告格式

- **8 字节 boot keyboard 报告**，**Report ID = 1**。布局：`byte0` = 修饰键位图（左 Ctrl/Shift/Alt/GUI = 0x01/0x02/0x04/0x08，右 0x10/0x20/0x40/0x80），`byte1` = 保留（固定 0），`byte2..7` = 最多 6 个 keycode。
- 一次按键 = **按下帧 → 8ms → 释放帧（全零）**；间隔宏 `HID_KB_FRAME_GAP_MS`，避免主机把两帧合并成一个长按。
- 发送调用：`esp_hidd_dev_input_set(dev, 0, 1, buf, 8)`（0 = 连接句柄槽，1 = Report ID）。
- 协议栈没起来或主机没连上时**丢弃按键**：计数 + 限速打印，不重试、不阻塞。
- 配对：设备显示 6 位码、主机输入（沿用 IDF `esp_hid_device` 例程默认）。

## 4. 4×4 键盘三层键映射

物理键标签取自 `keypad.c` 的 `s_keymap`：

```text
行0:  1   2   3   A
行1:  4   5   6   B
行2:  7   8   9   C
行3:  *   0   #   D
```

`D` 是**唯一的导航键**，本身永远不发 HID 报告，但在不同层有两个角色：

- **数字/编辑层、符号/方向层**：切到下一层（数字 → 符号 → 字母），进入字母层时从第 0 页开始；
- **字母层**：翻页（第 0 页 ↔ 第 1 页），**在第 1 页再按 `D` 回到数字/编辑层**——两页循环，兼作「退出字母层」。

日志：`键盘层 → <n>（<层名>）`；字母层另带页号与实际字母区间，例 `键盘层 → 字母层第 1 页（p..z，11 个字母；再按 D 换页/回数字层）`。
为什么导航键只留一个，见 [hid-principles.md](hid-principles.md) 第 5 节（16 个键装 26 个字母的约束推导）。

### 层 0 · 数字 / 编辑

| 行 | 列0 | 列1 | 列2 | 列3 |
| --- | --- | --- | --- | --- |
| 行0 | `1` → 数字 1 | `2` → 数字 2 | `3` → 数字 3 | `A` → Enter |
| 行1 | `4` → 数字 4 | `5` → 数字 5 | `6` → 数字 6 | `B` → Backspace |
| 行2 | `7` → 数字 7 | `8` → 数字 8 | `9` → 数字 9 | `C` → Tab |
| 行3 | `*` → Esc | `0` → 数字 0 | `#` → Space | `D` → 切层 |

### 层 1 · 符号 / 方向

| 行 | 列0 | 列1 | 列2 | 列3 |
| --- | --- | --- | --- | --- |
| 行0 | `1` → ↑ 上 | `2` → ↓ 下 | `3` → ← 左 | `A` → `.` |
| 行1 | `4` → → 右 | `5` → `,` | `6` → `-` | `B` → `_`（Shift+`-`） |
| 行2 | `7` → `/` | `8` → `:`（Shift+`;`） | `9` → `@`（Shift+`2`） | `C` → Space |
| 行3 | `*` → Tab | `0` → Enter | `#` → Backspace | `D` → 切层 |

### 层 2 · 字母（两页，每页 15 个字母槽）

字母按固定槽位取：**键 → 槽位（`s_alpha_keys` 里的下标）→ 字母 = `'a' + 页*15 + 槽位`**。
`s_alpha_keys = "1234567890*#ABC"`：字母槽位从**数字/符号区**（`1..0 * #`）开始，最后才是 `A B C`；
所以表里 `A` 键在第 0 页是 `d`、`B` 是 `h`、`C` 是 `l`（见下表，别按视觉位置猜）。
15 槽 × 2 页 = 30 个槽位，`a..z` 用掉 26 个，**第 1 页末尾 4 个槽位是空的**，按 `ESP_ERR_NOT_FOUND` 丢弃（不发明字符）。
`D` 是唯一导航键（不发 HID）：字母层里翻页，第 1 页再按回数字/编辑层。

| 行 | 列0 | 列1 | 列2 | 列3 |
| --- | --- | --- | --- | --- |
| 行0 | `1` → a / p | `2` → b / q | `3` → c / r | `A` → d / t |
| 行1 | `4` → e / u | `5` → f / v | `6` → g / w | `B` → h / x |
| 行2 | `7` → i / y | `8` → j / z | `9` → k / **空槽** | `C` → l / **空槽** |
| 行3 | `*` → m / **空槽** | `0` → n / **空槽** | `#` → o / **空槽** | `D` → 翻页 / 回层 |

（表内「a / p」= 第 0 页发 a、第 1 页发 p。**槽位按行优先数**：`1 2 3 A 4 5 6 B 7 8 9 C * 0 #` 共 15 个 +
`D` 导航，所以第 0 页 = a..o，第 1 页 = p..z（11 个）后接 4 个空槽。表与 `hid_kb.c` 的
`s_alpha_keys` / `s_kp_layout` 逐格一致，改一处必须同改另一处。）

## 5. 输入模式自动仲裁（产品决策，见 ADR-010）

- **仲裁点唯一**：`firmware/main/main.c:243 input_dispatch_key()`，唯一调用点是 `main.c:277`（`handle_keypad_events()` 里）。任何想消费按键的代码都必须经过这里。
- **判据唯一**：`hid_kb_is_connected()`（`hid_kb.h:56`；实现 `hid_kb.c:181`）= 协议栈就绪 **且** 主机已连接。
- **规则**：主机已连接 → 按键优先走 HID 发到主机，本机设置功能让位；主机断开 / 未连接 / BLE 起不来 → 自动回本机设置。
- **切换日志**（边沿触发 + 1 秒限速，`INPUT_MODE_LOG_MIN_INTERVAL_MS`）：连上 `输入态：键盘（按键将发送到主机）`；断开 `输入态：本机设置（按键仅作用于本机）`。没有按键时也会在 tick 里检查，所以能观察到「不动手也会切」。
- **失败回退**：上报主机失败一次即按本机设置处理这枚按键并 WARN，不重试、不阻塞（`main.c:255-267`）。
- **本机设置仍是占位**：`input_local_key_handle()`（`main.c:232`）只做显示 + 计数，真正的设置状态机下一轮做。

## 6. 已知限制（写清楚，别让人以为是 bug）

1. **中文不能直接输入**：HID 只发键码，中文要靠主机的输入法选词；设备端不发 IME 序列。
2. 不支持长按自动重复、不支持设备侧产生组合键（Ctrl/Alt/GUI 组合）、不支持多主机切换。
3. 单连接（`CONFIG_BT_NIMBLE_MAX_CONNECTIONS=1`）；同一时间只能连一台 PC 或手机。
4. 4x4 键盘的**扫描后端已换成真 GPIO 扫描**（`keypad_gpio.c`，行输出拉低 + 列输入上拉，20ms 周期 + 3 轮消抖），但**实物未到货、引脚未核对**，属于"代码在、未上板验证"；`keypad_stub.c` 保留在树里但已不参与编译。HID 发送链路与键映射表可以用 `hid_kb_send_keypad_key()` 旁路验证。
5. 蓝牙起不来不影响对时、显示与天气——键盘功能单独禁用。

## 7. 怎么验证（详见 [verification.md](verification.md) 的 V4-B）

1. 上电看串口：`BLE 协议栈就绪（NimBLE + esp_hid device）` 与 `NimBLE host 任务启动`。
2. 主机搜索设备并配对（6 位码），配对后串口出现 `输入态：键盘（按键将发送到主机）`。
3. 在主机输入框里发一个键，看到对应字符；断开主机，串口出现 `输入态：本机设置（按键仅作用于本机）`。
