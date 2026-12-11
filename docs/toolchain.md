# 工具链与环境

目标只有一个：**任何人拿到这台机器，按本文做完就能构建出一样的结果**。本文所有版本号与路径都是本机实测值，不是「一般情况」。

## 1. 版本锁定（实测）

| 组件 | 锁定值 | 怎么确认的 |
| --- | --- | --- |
| ESP-IDF | **v5.4.4**，`C:\Espressif\frameworks\esp-idf-v5.4.4` | `components/esp_common/include/esp_idf_version.h` 读到 MAJOR 5 / MINOR 4 / PATCH 4 |
| 构建用 Python | `C:\Espressif\python_env\idf5.4_py3.11_env`（3.11.2） | 目录存在；`IDF_PYTHON_ENV_PATH` 应指向它 |
| 引导用 Python | `C:\Espressif\tools\idf-python\3.11.2\python.exe` | 文件存在；必须置于 `PATH` 最前 |
| Xtensa 工具链 | `C:\Espressif\tools\xtensa-esp-elf\esp-14.2.0_20260121` | 目录存在；由 `export.ps1` 注入 `PATH` |
| 其它构建工具 | 同目录下的 `cmake`、`ninja`、`ccache`、`idf-exe 1.0.3` | 目录存在；不要单独升级 |
| 系统 Python | 3.13.16（**不可用于构建**） | `python --version` |
| target | esp32s3 | 工程与脚本固定；flash 按 8MB 配，PSRAM 关闭 |

升级含义：以上任一项变化，`docs/toolchain.md`、`.devcontainer/devcontainer.json`、`PROGRESS.md` 必须在同一次提交里更新，并回归 V1–V3。

## 2. 为什么钉 v5.4.4，以及和 v5.5 / 6.x 的关系

- **v5.4 是 LTS（长期支持）分支**，也是本机唯一已安装、已被实测验证的版本。本项目的技术风险应该花在外设驱动与网络降级上，不花在框架迁移上。
- **v5.5 不采用**：本机没有安装，本项目零验证。它能带来的东西（更新的组件与工具链）与本项目需求（WiFi + esp_http_client + BLE HID + SPI/I2C）基本没有交集。
- **6.x（含 6.1）不评估**：相对 v5 存在破坏性 API 变更，具体条目我们既未在本机核对，也不打算核对——升级对本项目零收益、纯风险。
- **唯一的升级触发条件**（满足其一才立项，且必须先加一条 ADR）：需要 v5.4 上不存在的芯片/组件能力；或者某个安全修复只 backport 到更新的分支。
- 反过来同样成立：**禁止在 v5.4.4 之外的环境里产出交付证据**。别人机器上 v5.5 编译通过不算 V2 通过。

## 3. 环境与工具链八坑：症状、成因、修复

已经踩实的**八条**：坑 1–5 是环境坑（Python/执行策略/路径编码），坑 6–8 是构建链路上的工具链与沙箱坑（尤其坑 6 会直接决定你能用哪种方式做验证）。坑 1–4 已收敛进 `scripts/bootstrap.ps1`（其中坑 2 还要求你在调用时写 `-ExecutionPolicy Bypass`）；坑 5 目前只能靠构建前手工置环境变量绕过。**编号与 `PROGRESS.md`「已知坑」一致**，两边同时改。

**不要绕过脚本手工 export**，否则每开一个新窗口都要重踩一遍。

### 坑 1 · 系统 Python 3.13 与 IDF 的 3.11 venv 不匹配

- **症状**：执行 export 或 `idf.py` 时报 Python 相关错误（找不到模块 / 解释器版本不符），或者 `IDF_PYTHON_ENV_PATH` 指向一个不该存在的路径。
- **成因**：IDF 5.4.4 的 Python 环境固定为 3.11.2（`C:\Espressif\python_env\idf5.4_py3.11_env`），而系统 `python` 是 3.13.16；`export.ps1` 需要用 3.11 解释器来引导。
- **修复**：
```powershell
$env:PATH = 'C:\Espressif\tools\idf-python\3.11.2;' + $env:PATH
```

### 坑 2 · export.ps1 的临时签名脚本被执行策略拦下

- **症状**：报 `Set-ExecutionPolicy` 相关错误，或者 export 只跑了一半、后面的 `idf.py` 找不到。
- **成因**：`export.ps1` 会 dot-source 一个临时签名脚本，默认的 `RemoteSigned` 策略不允许未签名的本地脚本执行。
- **修复**（只影响当前进程，不改系统策略）：
```powershell
Set-ExecutionPolicy -Scope Process -ExecutionPolicy Bypass -Force
```

### 坑 3 · 必须先设 IDF_PATH 再 dot-source export.ps1

- **症状**：export 报找不到 idf.py，或者 `IDF_PATH` 为空。
- **修复**：
```powershell
$env:IDF_PATH = 'C:\Espressif\frameworks\esp-idf-v5.4.4'
$null = & (Join-Path $env:IDF_PATH 'export.ps1') 2>&1
```

### 坑 4 · 仓库路径含全角括号 → kconfgen 崩在 UnicodeDecodeError

- **症状**：configure 阶段报 Python 异常，栈里能看到 `UnicodeDecodeError`，指向 `config.env` 或 kconfgen 生成的临时文件。
- **成因**：仓库路径里有全角字符（本机是 `Admin（无密码）`）；`kconfgen` 以 GBK 读 `config.env`，全角字符按 GBK 解释后解码失败。
- **修复**：`scripts/bootstrap.ps1` 已设 `$env:PYTHONUTF8 = '1'`，强制 Python 走 UTF-8：
%f%powershell
$env:PYTHONUTF8 = '1'
%f%
- **去掉会怎样**：立刻回到同一个 UnicodeDecodeError，configure 根本走不到编译。这是「脚本里必须有的三行」之一，不要为了「干净」删掉。

### 坑 5 · 同一路径下 ccache / ninja 在编译阶段崩（当前 V2 的头号阻塞）

- **症状**：
%f%text
terminate called after throwing an instance of 'std::filesystem::__cxx11::filesystem_error'
  what():  filesystem error: Cannot convert character sequence: Illegal byte sequence
%f%
- **成因**：ccache / ninja 内部要把路径做字符序列转换，遇到全角字符直接抛异常（MSYS2 侧工具链的窄字符路径限制）。它与坑 4 同源——都是「路径不纯 ASCII」，但一个发生在 Python 侧、一个发生在 C++ 侧。
- **修复（按顺序试）**：
  1. 构建前关掉 ccache。这一条已被验证可让 configure + 编译越过 ccache：
%f%powershell
$env:CCACHE_DISABLE = '1'
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\build.ps1
%f%
  2. 若仍复现，用纯 ASCII 目录做 junction，在那个路径里构建（**不要为此迁移用户目录**）：
%f%powershell
cmd /c mklink /J C:\espwc "C:\Users\Admin（无密码）\Documents\deepseek-harness\default-workspace\esp32-weather-clock"
cd C:\espwc
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\build.ps1
%f%
  3. 走到第 2 条时，把这一轮用的是哪条路径写进 `PROGRESS.md` 状态表 #10，否则下次没人知道产物是在哪生成的。

### 坑 6 · DSH 沙箱里 `idf.py build` / ninja 会死锁（替代验证办法）

- **症状**：在 DSH 的受限执行环境里跑 `idf.py build`（或 ninja）时任务长时间无输出、最终超时，停掉后留下半成品 `build/`。
- **成因**：沙箱对子进程/管道/文件句柄的限制与 ninja 的并发调度叠加，属于**执行环境限制**，不是项目配置问题。
- **对策**：在这个环境里不要用 `idf.py build` 做验证，改用两步替代验证（都在本机同一份源码上做，结论可复现）：
  1. **配置面**：跑 kconfgen 确认 `sdkconfig.defaults` 能被正确解析（必须带 `PYTHONUTF8=1`，见坑 4）。
  2. **语法面**：用真实 gcc 逐文件过 `-fsyntax-only -Wall -Wextra`（路径见坑 7）。
- **重要边界**：替代验证只能证明「语法 + 配置没问题」，**不能**证明能链接、更不能证明能上板——V2 的标准不变，仍需一次 `scripts/build.ps1` 退出码 0（在用户本机的普通 PowerShell 里跑）。

### 坑 7 · xtensa gcc 的真实路径比想象的多一层 `xtensa-esp-elf`

- **错**（Test-Path 为 False）：`C:\Espressif\tools\xtensa-esp-elf\esp-14.2.0_20260121\bin\xtensa-esp32s3-elf-gcc.exe`
- **对**（Test-Path 为 True）：`C:\Espressif\tools\xtensa-esp-elf\esp-14.2.0_20260121\xtensa-esp-elf\bin\xtensa-esp32s3-elf-gcc.exe`
- **说明**：日常构建不需要关心它——`export.ps1` 已经把正确目录注入 `PATH`。只有做坑 6 的替代验证、需要绝对路径时才用到上面第二行。

### 坑 8 · S3 的 `esp_bt.h` 在 `components/bt/include/esp32c3/include`

- **现象**：在 `components/bt/include/esp32s3/` 下找不到 `esp_bt.h`。
- **成因**：`components/bt/CMakeLists.txt` 把 ESP32-S3 映射到 C3 的 include 目录（同一个控制器的头文件复用），这是 IDF 的正常映射，不是安装残缺。
- **结论**：查蓝牙头文件时按映射去找（本机实测该路径存在），**不要**复制或软链到 `esp32s3/` 下——那会引入一份与 IDF 版本脱钩的副本。

### 一次跑通的最小片段（`bootstrap.ps1` 内部做的就是这些）

```powershell
Set-ExecutionPolicy -Scope Process -ExecutionPolicy Bypass -Force
$env:PATH = 'C:\Espressif\tools\idf-python\3.11.2;' + $env:PATH
$env:PYTHONUTF8 = '1'
$env:IDF_PATH = 'C:\Espressif\frameworks\esp-idf-v5.4.4'
$null = & (Join-Path $env:IDF_PATH 'export.ps1') 2>&1
$env:IDF_PYTHON_ENV_PATH
```

**成功标志**：最后一行输出 `C:\Espressif\python_env\idf5.4_py3.11_env`。

## 4. scripts 契约（唯一构建入口）

| 脚本 | 参数 | 做什么 | 退出码 |
| --- | --- | --- | --- |
| `scripts/bootstrap.ps1` | 无 | 导出 IDF 环境（幂等），打印 `IDF_PATH` 与 `idf.py` 绝对路径 | 0 = 环境可用 |
| `scripts/build.ps1` | `[-Target esp32s3]` | 调 bootstrap → `idf.py -B build build` | 透传 `idf.py` 的退出码 |
| `scripts/flash.ps1` | `-Port COMx`（必填） | build 后执行 `idf.py -p COMx flash` | 透传退出码 |
| `scripts/monitor.ps1` | `-Port COMx`（必填） | 执行 `idf.py -p COMx monitor`，提示 Ctrl+] 退出 | 透传退出码 |
| `scripts/verify.ps1` | `[-Fast]` | 默认跑 V1+V2；`-Fast` 只跑 V1；逐项打印 PASS/FAIL/PENDING | 任一项 FAIL → 非 0 |

脚本名与参数是三方共用接口，**不得改名改参**（AGENTS.md ④ 第 8 条）。所有脚本都在仓库根目录以 `powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts/xxx.ps1` 调用。

**宿主解释器**：本机实测**没有 PowerShell 7**（`pwsh` 不在 PATH），只有 Windows PowerShell 5.1，所以本文与 AGENTS.md 的命令一律写 `powershell`。脚本内部用 `Get-PowerShellHostExe` 自动选择宿主（先 `pwsh`、后 `powershell.exe`）；但脚本自己打印的后续提示仍写 `pwsh -File ...`，在 5.1 机器上照抄会报「无法将 pwsh 项识别为 cmdlet」——按本文用 `powershell` 即可。

## 5. devcontainer：可复现路径之一，与 Windows 原生二选一

`.devcontainer/devcontainer.json` 提供一个容器化的等价环境：镜像 `espressif/idf:release-v5.4`（对应 IDF 5.4 分支，容器内 `IDF_PATH=/opt/esp/idf`），仓库挂载到 `/workspace/esp32-weather-clock`。

用法（VS Code + Dev Containers 扩展）：
1. 安装 Docker Desktop 与 Dev Containers 扩展；
2. 命令面板 → `Dev Containers: Reopen in Container`；
3. 容器内直接 `idf.py --project-dir firmware build`——**不需要跑 bootstrap.ps1**，因为容器里 IDF 环境已经就绪。

必须遵守的两条：
- **二选一，别混用**：同一个工作区不要一会儿用容器构建、一会儿用 Windows 原生构建。两者的 CMake cache、绝对路径与目标三元组都不同，混用会得到「一行代码没改却编译失败」的假象。选定一条并写进 `PROGRESS.md`。
- **本机现状**：本机 `docker --version` 不可用，所以容器这条路在本机**未验证**，它只是「换机器 / 上 CI」时的可复现选项。日常开发走 Windows 原生 + `scripts/*.ps1`。

补充：容器内烧录需要把串口设备透传进容器（`--device`），在 Windows 上通常不如直接用原生 `scripts/flash.ps1` 省事——「容器构建 + 原生烧录」是允许的组合，但同一轮的 V2 结论必须来自同一条构建路径。

## 6. 常见失败速查

| 症状 | 最可能原因 | 第一动作 |
| --- | --- | --- |
| `idf.py` 不存在 | 没跑 bootstrap，或 export 被执行策略拦住 | 跑 `scripts/bootstrap.ps1`，看是否打印 idf.py 路径 |
| Python 模块找不到 / 解释器版本不符 | 用了系统 3.13 | 按坑 1 把 3.11.2 放到 `PATH` 最前 |
| 编译报 `sdkconfig` 相关怪错 | sdkconfig 是旧机器残留的生成物 | 删掉 `firmware/sdkconfig` 重新跑 `build.ps1` |
| 报 `idf_component.yml` 或 `managed_components` 相关错误 | 误引入外部组件 | 删掉该文件，按 AGENTS.md ④ 第 2 条处理 |
| flash/monitor 打不开端口 | COMx 写错 / 端口被占用 / 线只供电不传数据 | 设备管理器确认端口，换数据线，关掉别的串口工具 |
| 上电就看门狗复位 | 板子与配置不匹配（例如误开 PSRAM）或供电不足 | 确认没开 PSRAM、flash 按 8MB 配，换 USB 口与线 |
| `idf.py build` 长时间无输出、最后超时 | DSH 沙箱下 ninja 死锁 | 见坑 6：换用户本机普通 PowerShell 构建；本环境只做 kconfgen + `-fsyntax-only` 替代验证 |
| 找不到 `xtensa-esp32s3-elf-gcc` | 少写了一层 `xtensa-esp-elf` | 见坑 7 的正确路径；日常交给 `export.ps1` |
| 找不到 `esp_bt.h` | 在 `include/esp32s3/` 下找 | 见坑 8：S3 复用 `include/esp32c3/include` |
