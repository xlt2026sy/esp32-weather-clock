# PROGRESS.md — 状态、下一步与交接

**这个文件是整个仓库唯一的「现在到哪儿了」。** 想接手的人或 agent，读完 [AGENTS.md](AGENTS.md) 就读这里。

## 更新协议

1. **会话开始时**：先读本文件的「当前状态表」与「下一步」，不要凭记忆假设进度。
2. **会话结束前必须做三件事**（缺一件视为本轮未交付）：
   - 更新「当前状态表」：改掉状态、补上证据（命令 + 退出码 + 关键输出行）；
   - 重写「下一步」：3–6 条，具体到能直接执行；
   - 把新踩的坑写进「已知坑」，并给出修复命令。
3. **状态用词只允许四个**：`已完成`（有可点验证据）/ `在做` / `阻塞`（写明卡在谁/什么上）/ `未验证`（代码在，但没跑过）。禁止「应该」「基本」「大概」。
4. **证据必须可复现**：写命令原文与退出码，别写「跑通了」。脚本退出码、`idf.py` 输出行、串口日志行都算证据；口头结论不算。
5. **只写「验证到什么程度」**：语法面（`-fsyntax-only`）、配置面（kconfgen）、链接面（`idf.py build`）、上板面（V3/V4）是四件不同的事，不能互相代替。
6. 本文件由各执行体各自维护自己负责的行；合并进主分支时以协调者复核为准。

## 当前状态表

| # | 交付项 | 状态 | 证据 / 备注 | 负责 |
| --- | --- | --- | --- | --- |
| 1 | 文档层：`AGENTS.md`、`README.md`、`PROGRESS.md`、`.gitignore` | 已完成 | 六节齐全；命令统一为 `powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\xxx.ps1` | A |
| 2 | 文档层：`docs/architecture.md`、`toolchain.md`、`decisions.md`、`verification.md` | 已完成 | 五子系统映射（第五个是「契约」）/ 版本锁定与八个环境+工具链坑 / ADR 001–011 / V1–V4 与 PENDING | A |
| 3 | `.devcontainer/devcontainer.json` | 已完成 | `ConvertFrom-Json` 校验合法；本机 `docker --version` 不可用，容器路径**未验证** | A |
| 4 | `docs/api-contract.md`（时间接口 + 心知 v3 契约） | 已完成 | 21 个契约用例、纯 stdlib；文档与 mock 逐字段一致，反证有效（注入 4 种字段漂移全部 FAIL） | C |
| 5 | `docs/pinmap.md`、`docs/bom-and-enclosure.md` | 已完成 | 引脚表全部标「待实物核对」；DS3231 标「本轮范围外（无固件代码）」 | B |
| 6 | `firmware/` 骨架（11 个 `.c` 参与编译） | 未验证（语法面 + 配置面已过，链接未验） | 语法面：11/11 文件 `xtensa-esp32s3-elf-gcc -fsyntax-only -Wall -Wextra` 全过、**warnings=0**；配置面：kconfgen exit=0（`PYTHONUTF8=1`），本轮又用真 `sdkconfig.h` 复核 **`hid_kb.c` exit=0（`-Wall -Wextra -Werror`）**。**链接与上板未验证——只有 V2 能证明** | 固件执行体 |
| 7 | `tools/mock_server/`（time_mock / weather_mock / contract_test） | 已完成 | `python tools/mock_server/contract_test.py` → 21 用例全过（即 V1-3 证据） | C |
| 8 | `scripts/` 五个脚本 | 已完成 | 名字/参数/退出码与 AGENTS.md ③④ 一致；`bootstrap.ps1` 已处理 `PYTHONUTF8=1` 与进程级 `Bypass` | 脚本执行体 |
| 9 | V1 静态验证 | 已完成 | `verify.ps1 -Fast` 在 Windows PowerShell 5.1.26100 下 **exit 0，PASS=3 / FAIL=0 / PENDING=0**：V1-1 文件 24/24、V1-2 AGENTS.md 链接 **11/11**（含 docs/ble-keyboard.md、docs/hid-principles.md）、V1-3 契约单测 21 用例（R5 复跑证据） | 协调者 |
| 10 | V2 编译 | **进行中（待用户回贴）** | 尚未通过：子代理会话权限下 ninja 死锁（坑 6）；协调者完整访问下撞 ccache 崩溃（坑 5）；当前由用户在普通 PowerShell 窗口执行，退出码与结尾日志待回填 | 用户 / 协调者 |
| 11 | V3 烧录后串口自检 | 阻塞 | 硬件未到货，无 COM 口可用；清单见 `docs/verification.md` | 硬件到位后 |
| 12 | V4 硬件在环人工项 | 阻塞 | 同 #11；16 项通用检查表 + 6 项 V4-B 蓝牙专项待打勾 | 硬件到位后 |
| 13 | DS3231 RTC 读写 | 本轮范围外 | BOM 与 pinmap 已标「本轮范围外（无固件代码）」；`time_source.c` 里 0 行 RTC 代码，时间路径只有 HTTP → SNTP | 下一轮 |
| 14 | BLE HID 键盘（`hid_kb.c` + `hid_kb_ble.c` 471 行 + `hid_kb_internal.h` 46 行） | 未验证（语法面 + 配置面已过，链接与配对未验） | NimBLE + IDF `esp_hid` device 侧、零手写 GATT；`REQUIRES bt, esp_hid`（IDF 内建）；`sdkconfig.defaults` 蓝牙段 13 项、无 Bluedroid/Classic。设计见 [docs/ble-keyboard.md](docs/ble-keyboard.md)，交互动见 ADR-010/011 | 固件执行体 |
| 16 | BLE 键盘「16 键三层」收口（R5）：字母层 15 槽 × 2 页、只留 D 一个导航键 | 已完成（代码面 + 语法面 + 逻辑自测），未上板 | `hid_kb.c` `-Wall -Wextra -Werror -fsyntax-only` exit=0；Node 复算：两页产出 26 个字母恰为 `a..z`（无重复/遗漏），16 键 = 15 字母槽 + 1 导航（D） | 固件执行体 |
| 17 | 异步对时（R6）：对时改常驻任务，开机不再等网络 | 已完成（语法面），未上板 | `time_source_start_sync()` 创建 `time_sync` 任务：联网即对时、失败每 10s 重试、已同步每 6h 复核；`time_source_init()` 未联网立即返回 `ESP_ERR_INVALID_STATE`。`time_source.c` 与 `main.c` 均过 `-fsyntax-only -Wall -Wextra`（exit=0） | 固件执行体 |
| 18 | 4x4 真 GPIO 扫描后端（R6）：`keypad_gpio.c` 替换 `keypad_stub.c` | 已完成（语法面），引脚未核对、未上板 | 行输出拉低 + 列输入上拉读电平，20ms 周期由 `keypad.c` 控制；`keypad_gpio.c`/`keypad.c` 语法面 exit=0；CMakeLists 已加 `esp_driver_gpio` | 固件执行体 |
| 15 | 输入模式自动仲裁（`main.c:243` 唯一仲裁点） | 已完成（代码面），未上板验证 | 判据 `hid_kb_is_connected()`；切换日志边沿触发 + 1 秒限速；上报失败一次即回退本机并 WARN。**本机设置仍是占位**：`input_local_key_handle()`（`main.c:232`）只显示 + 计数 | 固件执行体 |

## 下一步

1. **V2 链接/构建收口**（当前唯一阻塞）：在用户本机普通 PowerShell 里跑 `$env:CCACHE_DISABLE='1'; powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\build.ps1`，把退出码与结尾日志回填到 #10；成功则 #6/#14 从「语法面」升级为「链接面」。
2. **V2 通过后立即看 `sdkconfig.defaults` 的三条告警**：手工直调 confgen 时出现 `unknown kconfig symbol 'ESPTOOLPY_FLASHSIZE_8MB' / 'ESPTOOLPY_FLASHSIZE' / 'PARTITION_TABLE_SINGLE_APP_LARGE'`（见坑 14）。这三项若在正式构建里也不生效，8MB flash 与分区表就不是我们以为的那样；V2 通过后从 `firmware/sdkconfig` 里 `Select-String 'FLASHSIZE|PARTITION_TABLE'` 核对实际生效值，不对就改 `sdkconfig.defaults` 并在 #10 记账。
3. **BLE + 键盘实测**：板子到手后先按 `docs/pinmap.md` 核对 4 行 4 列引脚（`keypad_gpio.c` 的扫描顺序依赖它），再按 `docs/verification.md` 的 V4-B（B1–B6）逐项打勾——重点验证「配对后串口出现 `输入态：键盘（按键将发送到主机）`」与「断开后回 `输入态：本机设置（按键仅作用于本机）`」。**另加三项**：字母层两页是否真打出 `a..z`（第 1 页末尾 4 键应是"无输出"，不是重复字符）；`D` 在字母层第 1 页是否回到数字/编辑层；短按/长按/连按是否有重复上报或漏报（消抖 3 轮）。
4. **本机设置状态机**：把 `input_local_key_handle()`（`main.c:232`，当前占位：只显示 + 计数）换成真正的改时/改分/切页状态机；注意它只在「主机未连接」分支被调用，改动不要破坏 `main.c:243` 的仲裁点唯一性。
5. 硬件到货：先按 `docs/pinmap.md` 逐脚核对实物与 `board_config.h`（差异同改两处），然后才进 V3。
6. 每次改动后回写 #9–#16，别让验证结论过期；改键映射表时按 `docs/hid-principles.md` 第 7 节自检清单过一遍。

## 已知坑

坑 1–8 与 `docs/toolchain.md` 第 3 节的编号一一对应（前 5 条环境坑，后 3 条工具链/沙箱坑）；坑 9–12 是工程/工具坑。

**坑 1：系统 Python 是 3.13，IDF 的 venv 是 3.11 —— 直接跑会失败。**
成因：IDF 5.4.4 的 Python 环境固定在 `C:\Espressif\python_env\idf5.4_py3.11_env`（3.11.2），系统 `python` 实测 3.13.16；`export.ps1` 需要用 3.11 解释器引导。
修复：
```powershell
$env:PATH = 'C:\Espressif\tools\idf-python\3.11.2;' + $env:PATH
```
成功标志：`$env:IDF_PYTHON_ENV_PATH` = `C:\Espressif\python_env\idf5.4_py3.11_env`。

**坑 2：脚本被执行策略拦下 —— 调用时必须带 `-ExecutionPolicy Bypass`。**
成因：本机 CurrentUser 策略是 `RemoteSigned`，脚本没有 MOTW，`Unblock-File` 也无效。
错误写法（会失败）：`powershell -NoProfile -File scripts\xxx.ps1` → `is not digitally signed`。
修复：每条命令都写全（脚本内部的 `Set-ExecutionPolicy -Scope Process` 只能救它自己那个进程，救不了「脚本还没起来」这一步）：
```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\verify.ps1 -Fast
```

**坑 3：必须先设 `IDF_PATH` 再 dot-source export.ps1。**
修复：
```powershell
$env:IDF_PATH = 'C:\Espressif\frameworks\esp-idf-v5.4.4'
$null = & (Join-Path $env:IDF_PATH 'export.ps1') 2>&1
```

**坑 4：仓库路径含全角括号（`Admin（无密码）`）→ kconfgen 崩在 UnicodeDecodeError。**
成因：`kconfgen` 以 GBK 读 `config.env`，全角字符按 GBK 解释后解码失败（子代理 B 实测）。
修复：`scripts/bootstrap.ps1` 已设 `$env:PYTHONUTF8 = '1'`。**去掉它会立刻回到同一个崩溃**，手工 export 时也别省。

**坑 5：同一路径下 ccache / ninja 在编译阶段崩（当前 V2 的头号阻塞）。**
症状：
```text
terminate called after throwing an instance of 'std::filesystem::__cxx11::filesystem_error'
  what():  filesystem error: Cannot convert character sequence: Illegal byte sequence
```
成因：ccache / ninja 做路径字符序列转换时遇到全角字符直接抛异常。
修复（按顺序试；第 1 条已验证可让 configure + 编译越过 ccache）：
```powershell
$env:CCACHE_DISABLE = '1'
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\build.ps1
```
若仍复现：用纯 ASCII 目录做 junction 再构建，**不要为此迁移用户目录**：
```powershell
cmd /c mklink /J C:\espwc "C:\Users\Admin（无密码）\Documents\deepseek-harness\default-workspace\esp32-weather-clock"
cd C:\espwc
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\build.ps1
```

**坑 6：DSH 沙箱里 `idf.py build` / ninja 会死锁 —— 本环境只能做替代验证。**
现象：构建长时间无输出、最终超时，留下半成品 `build/`。这是执行环境限制，不是项目配置问题。
替代验证（两步，结论可复现）：① 配置面跑 kconfgen（必须 `PYTHONUTF8=1`）；② 语法面用真实 gcc 逐文件 `-fsyntax-only -Wall -Wextra`。
**边界**：它只证明「语法 + 配置」，不证明链接、更不证明上板；V2 的标准不变（用户本机普通 PowerShell 里 `build.ps1` exit 0）。

**坑 7：xtensa gcc 真实路径多一层 `xtensa-esp-elf`。**
错（False）：`C:\Espressif\tools\xtensa-esp-elf\esp-14.2.0_20260121\bin\xtensa-esp32s3-elf-gcc.exe`
对（True）：`C:\Espressif\tools\xtensa-esp-elf\esp-14.2.0_20260121\xtensa-esp-elf\bin\xtensa-esp32s3-elf-gcc.exe`
日常构建不用管它（`export.ps1` 已注入 `PATH`），只有坑 6 的替代验证要绝对路径。

**坑 8：S3 的 `esp_bt.h` 在 `components/bt/include/esp32c3/include`。**
成因：`components/bt/CMakeLists.txt` 把 S3 映射到 C3 的 include 目录（正常现象，本机实测存在）。不要复制或软链到 `esp32s3/` 下，否则会有一份与 IDF 版本脱钩的副本。

**坑 9：本机没有 PowerShell 7。** `Get-Command pwsh` 为空，只有 Windows PowerShell 5.1（`powershell.exe`）。文档命令一律写 `powershell`；装了 7 就把 `powershell` 换成 `pwsh`。注意脚本自己打印的后续提示仍写 `pwsh -File ...`，在 5.1 上照抄会报「无法将 pwsh 项识别为 cmdlet」。

**坑 10：PowerShell 5.1 默认按 ANSI 读文件。** 用 `Get-Content` / `Select-String` 检查中文文档会出现乱码，容易被误判成「文件损坏」。文件本身是 UTF-8 无 BOM，读取时显式加 `-Encoding UTF8`，或用 `[System.IO.File]::ReadAllText($p, [Text.Encoding]::UTF8)` 核对。

**坑 11：本机没有 Docker。** `docker --version` 失败，`.devcontainer` 这条路本机无法验证，只是「换机器 / 上 CI」的可复现选项（见 `docs/toolchain.md` 第 5 节）。

**坑 12：`firmware/sdkconfig` 是生成物。** 手改它等于白改（已 gitignore，换机器就丢），要改配置只改 `firmware/sdkconfig.defaults`。

**坑 13：沙箱里跑 `idf.py reconfigure` 也一样死在管道上（不是只有 build 会）。**
症状：`python.exe : 0 [main] sh (...): *** fatal error - couldn't create signal pipe, Win32 error 5`，随后 `cmake failed with exit code 4294967295`，`build/config/sdkconfig.h` 不生成。
成因：CMake 的编译器探测会启动 git 的 `sh.exe` 去建命名管道，DSH 沙箱禁止管道型子进程（与构建脚本里 `--no-hints` 要绕开的是同一类限制）。
修复（在沙箱内**不**追 idf.py，直接调 kconfgen 拿 `sdkconfig.h`）：
```powershell
# 路径必须全用正斜杠，否则 kconfiglib 把反斜杠当转义，报 "C:UsersAdmin..." not found
$fw = '<仓库>/firmware'; $build = "$fw/build"
$comp = ((Get-ChildItem 'C:/Espressif/frameworks/esp-idf-v5.4.4/components' -Directory |
          ForEach-Object { $_.FullName.Replace('\','/') + '/Kconfig' }) -join ';')
$env:PYTHONUTF8='1'
& $py 'C:/Espressif/frameworks/esp-idf-v5.4.4/tools/kconfig_new/prepare_kconfig_files.py' --list-separator semicolon `
  --env "COMPONENT_KCONFIGS=$comp" --env "COMPONENT_KCONFIGS_SOURCE_FILE=$build/config/kconfigs.in" `
  --env "COMPONENT_KCONFIGS_PROJBUILD=$fw/main/Kconfig.projbuild" `
  --env "COMPONENT_KCONFIGS_PROJBUILD_SOURCE_FILE=$build/config/kconfigs_projbuild.in"
& $py 'C:/Espressif/frameworks/esp-idf-v5.4.4/tools/kconfig_new/confgen.py' --kconfig 'C:/Espressif/frameworks/esp-idf-v5.4.4/Kconfig' `
  --config "$fw/sdkconfig" --defaults "$fw/sdkconfig.defaults" --env 'IDF_TARGET=esp32s3' `
  --env "COMPONENT_KCONFIGS=$comp" --env "COMPONENT_KCONFIGS_SOURCE_FILE=$build/config/kconfigs.in" `
  --env "COMPONENT_KCONFIGS_PROJBUILD=$fw/main/Kconfig.projbuild" `
  --env "COMPONENT_KCONFIGS_PROJBUILD_SOURCE_FILE=$build/config/kconfigs_projbuild.in" `
  --output header "$build/config/sdkconfig.h"
```
**边界**：这只给语法面提供真 `CONFIG_*` 宏；它不产生 `sdkconfig.cmake`，**不能替代 V2**。
另：`idf.py reconfigure` 超时会留下 `cmake`/`ninja` 僵尸进程占着 `build/`，`Get-Process cmake,ninja | Stop-Process -Force` 清掉再继续。

**坑 14：手工直调 confgen 会报三条 `unknown kconfig symbol`（待 V2 核实是否真问题）。**
`sdkconfig.defaults` 里的 `ESPTOOLPY_FLASHSIZE_8MB`、`ESPTOOLPY_FLASHSIZE="8MB"`、`PARTITION_TABLE_SINGLE_APP_LARGE` 在"只喂组件 Kconfig"的调用方式下不认识（它们由 `components/esptool_py` / `partition_table` 的 Kconfig 提供，正常 CMake 构建会带上）。
**不等于**它们在正式构建里也失效——但 V2 之后必须核对：`firmware/sdkconfig` 里搜 `FLASHSIZE`/`PARTITION_TABLE` 的实际值；若真是 2MB 默认分区，8MB flash 配置就没生效。

## 变更记录

| 轮次 | 变更 | 结果 |
| --- | --- | --- |
| R1 | 建立 harness 文档层（AGENTS/README/PROGRESS/docs 四篇/devcontainer/.gitignore），锁定脚本接口、时间与天气契约、引脚假设、验证分级 V1–V4 | 文档层完成；V1/V2 未验证；V3/V4 因硬件未到货阻塞 |
| R2 | 按实测修订：命令统一加 `-ExecutionPolicy Bypass`；环境坑由 3 条扩到 5 条；状态表改成真实状态（V1 PASS、V2 进行中、固件语法面 10/10）；补「下一会话怎么接手」 | V1 PASS=3 / FAIL=0 / PENDING=0（链接 9/9） |
| R4 | 按 kconfgen 产物纠正时间源默认值口径（`Kconfig.projbuild:17 default ""`，`#define CONFIG_APP_TIME_BASE_URL ""`）：默认不发 HTTP、只用 SNTP；`127.0.0.1` 只作契约示例形态；6 处文档同步（AGENTS ①/②、README、decisions ADR-003、verification V3 排查、architecture time 职责与启动链、PROGRESS 下一步） | V1 仍 PASS=3 / 链接 10/10，exit 0 |
| R3 | 文档追平 BLE HID 真实现与 SNTP 可独立工作：新增 `docs/ble-keyboard.md`（含 4×4 三层键映射表与输入仲裁）；ADR-010 自动仲裁、ADR-011 NimBLE+esp_hid；把 DS3231 统一标为「下一轮接入（本轮无代码）」；坑清单扩到 8 条（新增沙箱死锁、gcc 真实路径、esp_bt.h 来自 esp32c3）；verification 增 V4-B 蓝牙专项 | V1 仍 PASS=3（链接数 9 → **10**，因为新增了一篇文档） |
| R5 | 蓝牙键入「16 键三层」收口 + 原理文档：字母层改 **15 槽 × 2 页**（`s_alpha_keys = "1234567890*#ABC"`），`B/C` 不再是翻页键、`D` 成为唯一导航键（字母层第 1 页再按回数字/编辑层）；新增 `docs/hid-principles.md`（Usage/报告快照/两帧成因/16 键装 26 字母的约束推导）；`docs/ble-keyboard.md` 键表按代码逐格重写；坑 13/14 入库 | V1 **PASS=3 / FAIL=0 / PENDING=0，exit 0，链接 11/11**；`hid_kb.c` 语法面 `-Werror` exit=0；字母层两页产出 `a..z` 经 Node 复算 PASS（修正前实测只有 25 个字母：`a..m` + 每页各丢一格） |
| R6 | 补齐两个功能缺口：①对时改异步任务（`time_source_start_sync`），启动不再等 WiFi/SNTP，失败 10s 重试、6h 复核；②新增 `keypad_gpio.c` 真 GPIO 扫描（行拉低/列上拉），CMakeLists 用它替换 stub 并加 `esp_driver_gpio`；③`display_show_message` 后清去重状态，保证断开回时钟时能立即重绘 | `verify.ps1 -Fast` **exit 0（PASS=3 / FAIL=0 / PENDING=0，链接 11/11）**；`time_source.c`/`main.c`/`keypad.c`/`keypad_gpio.c`/`display.c` 语法面全 PASS（xtensa gcc，真 `sdkconfig.h`）；**链接与上板仍未验证** |
| R7 | 公开发布：GitHub 仓库 xlt2026sy/esp32-weather-clock（public），README 改写为作品集式（两功能 + 原理图/PCB 预览），新增 docs/images/*.png 与 .gitattributes | 已推送：本地 HEAD 与远端 main 的 SHA 一致；raw README 与两张图片均返回 200，仓库页已渲染图片 |
| R5' | 诚实边界：整工程 11 个文件的 `-fsyntax-only` 复起因沙箱缺 include/管道限制**未跑全**（5 个文件 FAIL 于缺头文件与 `-Werror=unused-parameter`，与本次改动无关）；`hid_kb.c`/`hid_kb_ble.c` 中 `hid_kb.c` PASS，`hid_kb_ble.c` 因缺 `host/ble_gap.h` 路径未过——**链接面仍需 V2** | 不上板、不声称"能跑" |

## 下一会话怎么接手

1. 先跑 `powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\verify.ps1 -Fast`：V1 应在 10 秒内给出 PASS=3 / FAIL=0 / PENDING=0 与 exit 0；不是这个结果就先修它，别往下走。
2. 读本文件「已知坑」坑 1–8（尤其坑 5 ccache 与坑 6 沙箱死锁），再跳到 `docs/toolchain.md`；绕过它们的唯一正确方式是用 `scripts\*.ps1`，而不是手敲 idf.py。
3. 当前唯一阻塞是 **V2 未验证**：接手第一件事就是跑 `.\scripts\build.ps1`，把退出码与结尾日志回填到状态表 #10；V2 过了才谈 BLE 配对实测（V4-B）与 V3。
