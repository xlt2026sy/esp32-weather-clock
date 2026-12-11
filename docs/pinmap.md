# 引脚表（ESP32-S3-DevKitC-1 / N16R8）

> **本文与 `firmware/main/board_config.h` 必须逐条一致**（GPIO 编号逐条对应，不能只对功能名）。
> 换板子时只改这两个文件，仓库里其他代码不得出现裸 GPIO 号。

## 0. 警告

- **全部引脚均为「待实物核对」**：下表是按功能可焊性与规避 strap / Flash / PSRAM 引脚做的规划，**没有在实物上验证过**。
- 焊之前先照第 3 节「上电前检查清单」逐条核对，核对结论回写 `docs/verification.md` 的 V4 人工项。
- 编号均为 **ESP32-S3 芯片 GPIO 编号**（不是排针位置、不是 Arduino 编号）。

## 1. 引脚分配表

| 功能 | 信号 | GPIO | 宏（board_config.h） | 备注 |
| --- | --- | --- | --- | --- |
| MAX7219 8 位 7 段 | DIN (MOSI) | **11** | `BOARD_MAX7219_PIN_DIN` | 待实物核对；SPI2_HOST MOSI |
| MAX7219 8 位 7 段 | CLK (SCLK) | **12** | `BOARD_MAX7219_PIN_CLK` | 待实物核对；SPI2_HOST SCLK |
| MAX7219 8 位 7 段 | CS (LOAD) | **10** | `BOARD_MAX7219_PIN_CS` | 待实物核对；低有效，软件片选 |
| 4x4 矩阵键盘 | ROW0 | **4** | `BOARD_KEYPAD_ROW0` | 待实物核对；输出，扫描时拉低 |
| 4x4 矩阵键盘 | ROW1 | **5** | `BOARD_KEYPAD_ROW1` | 待实物核对；输出 |
| 4x4 矩阵键盘 | ROW2 | **6** | `BOARD_KEYPAD_ROW2` | 待实物核对；输出 |
| 4x4 矩阵键盘 | ROW3 | **7** | `BOARD_KEYPAD_ROW3` | 待实物核对；输出 |
| 4x4 矩阵键盘 | COL0 | **15** | `BOARD_KEYPAD_COL0` | 待实物核对；输入 + 上拉 |
| 4x4 矩阵键盘 | COL1 | **16** | `BOARD_KEYPAD_COL1` | 待实物核对；输入 + 上拉 |
| 4x4 矩阵键盘 | COL2 | **17** | `BOARD_KEYPAD_COL2` | 待实物核对；输入 + 上拉 |
| 4x4 矩阵键盘 | COL3 | **18** | `BOARD_KEYPAD_COL3` | 待实物核对；输入 + 上拉 |
| DS3231 RTC | SDA | **8** | `BOARD_I2C_PIN_SDA` | 待实物核对；I2C，4.7k 上拉到 3.3V |
| DS3231 RTC | SCL | **9** | `BOARD_I2C_PIN_SCL` | 待实物核对；I2C，4.7k 上拉到 3.3V |
| 板载 RGB（WS2812） | DIN | **48** | `BOARD_RGB_PIN` | 待实物核对；需 RMT 驱动，本轮不点亮 |
| 供电 | 3.3V | — | — | 见第 2 节 |
| 地 | GND | — | — | 所有模块必须共地 |

同一文件里还有两组非引脚常量：`BOARD_KEYPAD_ROWS/COLS`（4/4，矩阵规格）、
`BOARD_KEYPAD_SCAN_PERIOD_MS`（20ms 扫描周期）、`BOARD_DISPLAY_SPI_HZ`（1MHz 占位）、
`BOARD_RTC_I2C_ADDR`（0x68）。

## 2. 为什么是这些 GPIO（3 条理由）

1. **避开 USB（GPIO19/20）与串口（GPIO43/44）**：调试通道与烧录通道要长期可靠，不能被外设抢。
2. **避开 strap 引脚**：GPIO0（BOOT）、GPIO3、GPIO45、GPIO46 的上电电平决定启动模式，挂外设容易起不来。
3. **避开 Flash / PSRAM 占用的 GPIO26–37**：本项目虽不开 PSRAM，但板型假设可能被换成 R8 版本，固定不碰这段。

## 3. 电气注意

| 模块 | 供电 | 电平 | 注意 |
| --- | --- | --- | --- |
| MAX7219 模块（8 位 7 段成品板） | 模块 VCC 常标 **5V** | 逻辑输入 5V 设计，3.3V 一般可识别为高 | **S3 的 GPIO 不是 5V 容忍**。DIN/CLK/CS 由 S3 输出 3.3V 给 MAX7219 是安全的；MAX7219 没有回读信号，所以**不需要**电平转换。**禁止**把 5V 接到任何 S3 GPIO。 |
| 4x4 矩阵键盘 | 无源 | 3.3V 扫描 | 只用 S3 输出/输入。若键盘自带 5V 上拉，必须改成 3.3V。 |
| DS3231 模块 | 3.3V（或 5V，看模块有无 LDO） | I2C 3.3V | 若模块用 5V 供电且上拉电阻接到 5V，**会打坏 S3**。必须先量上拉电压。 |
| 板载 RGB | 内部 | 3.3V | 串 330–470Ω 限流更稳 |

## 4. 上电前检查清单

逐条打勾，任何一条没确认都不要上电：

1. [ ] **3.3V 供电与共地**：S3 开发板可由 USB 供电；MAX7219 / DS3231 若用外部电源，**S3 的 GND 必须与模块 GND 相连**，否则 SPI/I2C 全是乱码。
2. [ ] **MAX7219 的 VCC 与电平**：模块 VCC 按丝印接（多数 5V），但 **DIN/CLK/CS 只能接 S3 的 3.3V 输出**；确认模块设计不会把 5V 反灌到逻辑脚。
3. [ ] **矩阵键盘扫描方式**：确认是「行拉低、列上拉读取」的被动矩阵（无编码芯片）。若键盘带 PCF8574 一类编码芯片，本引脚表与 `keypad.c` 的扫描逻辑都不适用，必须重做。
4. [ ] **DS3231 电池与 I2C 上拉**：CR2032 已装且电压 ≥ 2.8V（否则掉电不保时）；SDA/SCL 各有 4.7kΩ 上拉到 **3.3V**；用万用表确认 SDA/SCL 对 GND 不超过 3.6V。
5. [ ] **无人占用检查**：GPIO 4/5/6/7/8/9/10/11/12/15/16/17/18 未被开发板上其他功能（LED、SD、摄像头排座）占用，且与 GPIO19/20（USB）无冲突。
6. [ ] **首次上电只接 USB**：先不接任何模块，确认串口有启动日志、无重启循环（V3 门禁）；然后逐块接入，每接一块看一次日志。

## 5. 换板子时改哪里

只改两处：

1. `firmware/main/board_config.h` —— 改宏值；
2. 本文第 1 节的表格 —— 与宏一一对应。

改完跑 `pwsh -File scripts/build.ps1` 与 `pwsh -File scripts/verify.ps1 -Fast`，
并在 `PROGRESS.md` 记一笔「引脚表已改，待实物核对」。注意 `firmware/sdkconfig.defaults` 里的
Flash 尺寸也要同步（本工程按 8MB 配）。
