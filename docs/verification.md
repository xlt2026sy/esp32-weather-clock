# 验证：V1 → V4

验证遵循「越便宜的检查越靠前」：能在 10 秒内否掉的问题，绝不拖到编译、烧录或人工装配阶段才暴露。级别之间**不可跳级**（AGENTS.md ④ 第 11 条）。

## 0. 一页速查

| 级别 | 查什么 | 命令 | 通过标准 | 现状 |
| --- | --- | --- | --- | --- |
| V1 | 必需文件、文档链接、契约单测 | `powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts/verify.ps1 -Fast` | 3 个子项全 PASS，退出码 0 | **已完成**：PASS=3 / FAIL=0 / PENDING=0，exit 0 |
| V2 | 能否编译出固件 | `powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts/build.ps1`（或 `verify.ps1` 第二段） | 退出码 0，生成 `*.bin` | **进行中**（ccache/ninja 崩溃见 [toolchain.md](toolchain.md) 坑 5；退出码待回贴） |
| V3 | 烧录后启动是否干净 | `scripts/flash.ps1 -Port COMx` → `scripts/monitor.ps1 -Port COMx` | 无 panic / 无复位循环，各模块初始化行齐全 | PENDING（硬件未到货） |
| V4 | 硬件在环人工项 | 无脚本，下表逐项打勾 | 每项有书面证据 | PENDING（硬件未到货） |

一次性跑完 V1+V2：`powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts/verify.ps1`，退出码 0 才算这一轮可交付。

## 1. V1 · 静态 / 文档 + 契约单测

**命令**：`powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts/verify.ps1 -Fast`（只跑 V1，不编译，约 10 秒）

三个子项：

1. **必需文件清单存在**——`AGENTS.md`、`README.md`、`PROGRESS.md`、`.gitignore`、`docs/` 五篇、`scripts/` 五个脚本、`firmware/CMakeLists.txt`、`firmware/sdkconfig.defaults`、`firmware/main/CMakeLists.txt`、`firmware/main/main.c`、`tools/mock_server/` 三个文件、`.devcontainer/devcontainer.json`。
2. **AGENTS.md 里每个相对 `.md` 链接目标存在**——检查的是 `AGENTS.md` ⑤ 文档索引里的相对路径。
3. **契约单测通过**——`python tools/mock_server/contract_test.py`，校验 mock 实现与 [api-contract.md](api-contract.md) 一致（含签名与错误码分支）。

**失败时先看哪里**

| 失败信息 | 含义 | 第一动作 |
| --- | --- | --- |
| 缺文件（打印出清单差集） | 某个交付体还没落地，或文件被改名 | 别猜，按差异路径去找负责方；不要为了过检建空文件 |
| 链接目标缺失 | 文档里链接写错，或目标文件尚未创建 | 若目标是 `docs/api-contract.md` / `pinmap.md` / `bom-and-enclosure.md`，那是 B/C 未交付；其余是链接写错 |
| contract_test 断言失败 | mock 与契约不一致（字段名、签名算法、错误码） | 先看 [api-contract.md](api-contract.md) 的权威定义，再决定改 mock 还是改文档——**不允许只改 mock 让它过** |

**当前结果**：`verify.ps1 -Fast` 在 Windows PowerShell 5.1.26100 下 exit 0，PASS=3 / FAIL=0 / PENDING=0（V1-1 文件 24/24、V1-2 AGENTS.md 链接 **10/10**（新增 docs/ble-keyboard.md，链接数由 9 变 10）、V1-3 契约单测 21 用例）。注意这只证明「静态面 + 契约面」对齐，**不证明固件能链接**——那是 V2 的事。

## 2. V2 · 编译

**命令**：`powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts/build.ps1`（默认 `-Target esp32s3`），或 `powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts/verify.ps1` 的第二段。

**通过标准**：退出码 0；`firmware/build/` 下出现 `*.bin`；没有 error。warning 不阻塞，但必须在 `PROGRESS.md` 记一行（否则下一轮就忘了）。

**失败时先看哪里**

| 现象 | 最可能原因 | 第一动作 |
| --- | --- | --- |
| 报 Python 模块/解释器错误 | 用了系统 Python 3.13 | 先跑 `scripts/bootstrap.ps1`，确认 `IDF_PYTHON_ENV_PATH` 是 3.11 那条路径 |
| 找不到 `idf.py` | 没走 bootstrap，export 被策略拦住 | 见 [toolchain.md](toolchain.md) 坑 1–5 |
| sdkconfig 相关怪错 | 旧机器残留的 `firmware/sdkconfig` | 删掉它，重新 `build.ps1` |
| 报 `idf_component.yml` / `managed_components` | 误引入外部组件 | 删除该文件（ADR-009） |
| target 不符（例如默认 esp32） | 命令没带 `--project-dir firmware` 或没走脚本 | 只用 `scripts/build.ps1` |

## 3. V3 · 烧录后串口自检

**前置**：V2 已 PASS；板子已连接；`docs/pinmap.md` 的引脚已与实物核对过一遍。

**步骤**
```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts/flash.ps1 -Port COM5     # 先 build 再烧录
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts/monitor.ps1 -Port COM5   # 看日志，Ctrl+] 退出
```

**通过标准**（115200 波特率）
1. 出现启动横幅（版本号/项目名），说明固件确实在跑。
2. 按序出现各子系统初始化行：`net` → `time` → `weather` → `ui` → `input` → `hid`（具体日志标签以 `firmware/main/main.c` 为准）。
3. **没有** `Guru Meditation` / `backtrace` / `abort()` / 复位循环（同一份日志里反复出现启动横幅即为复位循环）。
4. 断网场景（关掉 AP 或用错误凭据）下，日志出现「HTTP 时间源失败 → SNTP 兜底」的痕迹，且**设备不重启**。
5. 有 key 时必须出现一次成功的心知响应痕迹；无 key 时必须明确打印「mock」。

**失败时先看哪里**：复位循环 → 先查供电与 flash 配置（是否误开 PSRAM）、再查分区表；完全没日志 → COMx/波特率/线材；连不上 WiFi → 凭据是否真的从 Kconfig 注入（`idf.py --project-dir firmware menuconfig` 里能看到才算）；时间源连不上 → 先确认 `CONFIG_APP_TIME_BASE_URL` **不是空的**（默认空 = 根本不发 HTTP，只会看到 SNTP 日志），再看填进去的 base URL 设备能否访问（要填 PC 的局域网 IP；填 `127.0.0.1` 等于让设备连自己）。

## 4. V4 · 硬件在环人工检查表

V4 没有脚本，只能人做。每一项都要求「看到什么 = 通过」，结果记进 `PROGRESS.md`（PASS 写证据，未做写 PENDING）。

| # | 检查项 | 通过标准 | 现状 |
| --- | --- | --- | --- |
| 1 | MAX7219 上电点亮 | 8 位数码管全部点亮、无缺位 | PENDING |
| 2 | 段码正确性 | 显示 `88:88:88` 自检图案时无缺段、无重影 | PENDING |
| 3 | 走时精度 | 与手机对时，误差 ≤ 2s（对时成功后持续 10 分钟观察） | PENDING |
| 4 | 断网降级 | 关掉 AP 后继续走时，界面/日志明确显示离线或 SNTP 兜底 | PENDING |
| 5 | 恢复联网 | 重新开 AP 后自动恢复对时，无需重启 | PENDING |
| 6 | 天气展示 | 显示当前城市天气文本与温度，与手机天气一致 | PENDING |
| 7 | 生活指数 | `dressing` / `sport` / `car_washing` 三项都能翻到 | PENDING |
| 8 | 无 key 走 mock | 清空 Kconfig 里的 key 重新烧录，仍出数据且日志标 mock | PENDING |
| 9 | 键盘全键 | 4x4 共 16 键逐个按下都能识别，无串键 | PENDING |
| 10 | 键盘去抖 | 快速连按不重复触发，长按不抖动 | PENDING |
| 11 | RTC 读写 | 拔掉纽扣电池重新上电，软件能识别 RTC 失效并重新对时 | PENDING |
| 12 | RTC 掉电保持 | 断电 10 分钟后上电，时间误差 ≤ 2s | PENDING |
| 13 | BLE 连接 PC | PC 能发现并配对，按键能在记事本里打出对应字符 | PENDING |
| 14 | BLE 连接手机 | Android 或 iOS 连接后同样能打字 | PENDING |
| 15 | 外壳装配 | 亚克力层叠无压迫、屏可视、USB 口可插拔、无松动异响 | PENDING |
| 16 | 24 小时长稳 | 连续运行 24 小时无重启、无内存持续下降（`esp_get_free_heap_size` 前后对比） | PENDING |

### 4.1 V4-B · BLE HID 专项检查表（新增）

键盘链路现在已是真实现（见 [ble-keyboard.md](ble-keyboard.md)），上板后按下面顺序做一遍，**每一条都写着"看到什么 = 通过"**：

| # | 步骤 | 看到什么 = 通过 | 现状 |
| --- | --- | --- | --- |
| B1 | 上电看串口启动日志 | 出现 `BLE 协议栈就绪（NimBLE + esp_hid device）` 与 `NimBLE host 任务启动`，且无 panic | PENDING（硬件未到货 + V2 未过） |
| B2 | 主机（PC 或手机）打开蓝牙搜索 | 能看到设备名并可发起配对；配对码为 **6 位数字**（设备显示、主机输入，沿用 IDF 例程默认） | PENDING |
| B3 | 配对成功后看串口 | 出现 `输入态：键盘（按键将发送到主机）` 一次（边沿触发 + 1 秒限速，不会刷屏） | PENDING |
| B4 | 在主机输入框里发一个键（键映射见 ble-keyboard.md §4） | 输入框出现对应字符/动作；层 0 的数字键打数字、`A` 行 Enter、`B` Backspace、`C` Tab | PENDING |
| B5 | 主动断开主机（关蓝牙或删配对） | 串口出现 `输入态：本机设置（按键仅作用于本机）`，且**设备不重启、对时与显示照常** | PENDING |
| B6 | 断开后再按键 | 按键只走本机设置（`input_local_key_handle()`，当前为占位实现，只显示 + 计数），不报错、不阻塞 | PENDING |

**已知限制（不是 bug，不要当缺陷提单）**：

- **中文字符不能直接输入**：HID 只发键码，中文必须靠主机的输入法选词；设备端不发 IME 序列。
- 不支持长按自动重复、不支持设备侧产生组合键、不支持多主机切换（`CONFIG_BT_NIMBLE_MAX_CONNECTIONS=1`）。
- 4x4 键盘已有真 GPIO 扫描后端（`keypad_gpio.c`），但实物未到货、行列引脚未核对：B4/B6 仍需先用 `hid_kb_send_keypad_key()` 旁路验证 HID，真实按键要等硬件到位后按 `docs/pinmap.md` 核对引脚再打勾。

## 5. 当前 PENDING 清单与原因

| 项 | 为什么 PENDING | 解除条件 |
| --- | --- | --- |
| V2 构建 | 未通过：子代理 B 的会话权限下 ninja 死锁；协调者以完整访问执行时撞上坑 5 的 ccache 崩溃；当前由用户在普通 PowerShell 窗口执行 | 回贴 `build.ps1` 退出码与结尾日志，且 `firmware/build/` 下出现 `*.bin` |
| V3 | 硬件未到货，没有可用 COM 口 | 板子到手 + 引脚核对完成 |
| V4 第 1–16 项 | 同上 | V3 PASS 后逐项人工打勾 |
| DS3231 相关（V4 第 11、12 项） | 本轮固件里没有 RTC 代码（`time_source.c` 只有 HTTP → SNTP 的系统时间），不是「没测」，是「没做」 | 补完 DS3231 读写后再打勾，并在 `PROGRESS.md` 更新 #13 |
| V4-B 第 B1–B6 项（BLE HID 专项） | 代码已是真实现，但没有板子：既没链接过（V2 未过），也无法配对实测 | V2 exit 0 + 板子到手后逐项打勾，并在 `PROGRESS.md` 更新 #14 |
| 容器路径（devcontainer） | 本机 `docker --version` 不可用 | 装上 Docker Desktop 后按 [toolchain.md](toolchain.md) 第 5 节验证 |

## 6. 验证纪律（四条）

1. **结论必须有命令与退出码**，不接受「我试过了没问题」。
2. **PASS 也要写证据**（关键输出行），否则下一轮无法证明它没退化。
3. **跳过级别要在 PROGRESS.md 写明原因与补偿方式**，默认不允许跳过。
4. 任何一次「为了过检而改检查条件」都视为违约——检查失败时先改代码或文档，最后才讨论改检查。
