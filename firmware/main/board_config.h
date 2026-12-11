#pragma once

/*
 * ============================================================================
 * 板型：ESP32-S3-DevKitC-1 (N16R8)
 * ----------------------------------------------------------------------------
 * 本文件是引脚分配的唯一来源（固件侧），必须与 docs/pinmap.md 逐条一致。
 * 换板子时只改本文件与 docs/pinmap.md。
 *
 * 【全部引脚均为规划值，待实物核对】—— 焊之前先照 docs/pinmap.md 的上电前
 * 检查清单逐条核对，尤其注意 strap 引脚与 PSRAM/Flash 占用引脚。
 * ============================================================================
 */

/* ---- MAX7219 8 位 7 段数码管（SPI，软件片选） ---------------- 待实物核对 ---- */
#define BOARD_MAX7219_PIN_DIN   11  /* MOSI */
#define BOARD_MAX7219_PIN_CLK   12  /* SCLK */
#define BOARD_MAX7219_PIN_CS    10  /* 片选，低有效 */

/* ---- 4x4 矩阵键盘：行输出 / 列输入 --------------------------- 待实物核对 ---- */
#define BOARD_KEYPAD_ROW0       4
#define BOARD_KEYPAD_ROW1       5
#define BOARD_KEYPAD_ROW2       6
#define BOARD_KEYPAD_ROW3       7

#define BOARD_KEYPAD_COL0       15
#define BOARD_KEYPAD_COL1       16
#define BOARD_KEYPAD_COL2       17
#define BOARD_KEYPAD_COL3       18

/* ---- DS3231 RTC（I2C） --------------------------------------- 待实物核对 ---- */
#define BOARD_I2C_PIN_SDA       8
#define BOARD_I2C_PIN_SCL       9
#define BOARD_RTC_I2C_ADDR      0x68  /* DS3231 固定 7 位地址 */
#define BOARD_I2C_SPEED_HZ      100000

/* ---- 板载 RGB 灯 --------------------------------------------- 待实物核对 ---- */
#define BOARD_RGB_PIN           48    /* WS2812，需外部 RMT 驱动，本轮不点亮 */

/* ---- 键盘矩阵规格 ---------------------------------------------------------- */
#define BOARD_KEYPAD_ROWS       4
#define BOARD_KEYPAD_COLS       4

/* ---- 时序占位（驱动落地时按实物调整） -------------------------------------- */
#define BOARD_KEYPAD_SCAN_PERIOD_MS 20
#define BOARD_DISPLAY_SPI_HZ        1000000
