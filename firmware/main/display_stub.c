/*
 * display_stub.c —— 显示后端 stub（本轮唯一允许的"假实现"之一）
 *
 * 为什么本轮不做真驱动：
 *   1) MAX7219 实物未到货，引脚全部"待实物核对"，写死 SPI 时序没有验证对象；
 *   2) 显示层接口（show_clock/show_weather/show_message）先冻结，
 *      后端替换不影响业务代码；
 *   3) V2 的门禁只要"能编过 + 串口有自检日志"，日志本身就是这一步的证据。
 *
 * 后续接真驱动的落点：
 *   - 新增 display_max7219.c，用 esp_driver_spi 的 spi_bus_initialize +
 *     spi_bus_add_device(SPI2_HOST, CS=BOARD_MAX7219_PIN_CS)，
 *     DIN=GPIO11 / CLK=GPIO12 由 SPI 外设驱动；
 *   - 按 MAX7219 寄存器协议（0x09 译码模式 / 0x0A 亮度 / 0x0B 扫描位数 /
 *     0x0C 开关）发 16bit 帧：高位寄存器地址，低位数据；
 *   - 在 firmware/main/CMakeLists.txt 里把本文件换成 display_max7219.c。
 */
#include "display.h"

#include "esp_log.h"

#include "board_config.h"

static const char *TAG = "display_stub";

void display_backend_init(void)
{
    ESP_LOGI(TAG, "后端 stub 初始化：MAX7219 DIN=GPIO%d CLK=GPIO%d CS=GPIO%d（待实物核对，未驱动 SPI）",
             BOARD_MAX7219_PIN_DIN, BOARD_MAX7219_PIN_CLK, BOARD_MAX7219_PIN_CS);
    ESP_LOGI(TAG, "8 位 7 段型号约定：共阴极 / BCD 译码模式 / 亮度寄存器 0x0A 初值 0x03");
}

void display_backend_render_clock(const char *seven_seg, const char *pretty, bool synced)
{
    ESP_LOGI(TAG, "[时钟] 七段位=%s | %s | 对时状态=%s",
             seven_seg, pretty, synced ? "已同步" : "未同步");
}

void display_backend_render_weather(const char *line)
{
    ESP_LOGI(TAG, "[天气] %s", line);
}

void display_backend_render_message(const char *line0, const char *line1)
{
    if (line0[0] == '\0' && line1[0] == '\0') {
        ESP_LOGI(TAG, "[消息] (清屏)");
        return;
    }
    ESP_LOGI(TAG, "[消息] %s | %s", line0, line1);
}
