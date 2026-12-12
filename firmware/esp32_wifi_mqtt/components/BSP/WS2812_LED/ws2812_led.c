#include "ws2812_led.h"
#include "esp_log.h"
#include "driver/gpio.h"
#include "led_strip.h"

//ws2812的句柄
static led_strip_handle_t led_strip;

 /** 初始化WS2812
 * @param 无
 * @return 无 
*/
/**
 * @brief WS2812灯带初始化函数，基于RMT外设驱动
 * @note 硬件连接：WS2812数据引脚接GPIO18；板载一共3颗灯珠
 * @note WS2812数据时序由ESP32 RMT硬件外设生成，无需CPU软件模拟时序
 * @return 无返回值，创建led_strip句柄，全局变量led_strip保存句柄
 */
void my_led_flash_init(void)
{
    // ===================== LED灯带基础配置结构体 =====================
    led_strip_config_t strip_config = {
        .strip_gpio_num = GPIO_NUM_18,         // WS2812数据线连接的GPIO引脚
        .max_leds = 3,                         // 灯带LED总数量，项目使用3颗WS2812
        .led_model = LED_MODEL_WS2812,         // 指定LED芯片型号：WS2812
        .color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB, // WS2812颜色顺序GRB（绿、红、蓝），不是RGB，写错颜色会错乱
        .flags = {
            .invert_out = false,               // 是否反转输出电平；false=不反转，WS2812默认不需要电平反转
        }
    };

    // ===================== RMT后端外设配置结构体 =====================
    // ESP-IDF的led_strip底层依赖RMT外设来生成WS2812的高低电平时序
    led_strip_rmt_config_t rmt_config = {
        .clk_src = RMT_CLK_SRC_DEFAULT,        // RMT时钟源，使用系统默认时钟
        .resolution_hz = 10*1000*1000,         // RMT计数器分辨率：10MHz；决定RMT时序精度，WS2812常用10M
        .mem_block_symbols = 0,                // RMT内存块符号数量，填0代表自动分配，简化配置
        .flags = {
            .with_dma = 0,                     // 是否开启DMA。0=关闭DMA；LED数量少（仅3颗）不需要DMA，节省资源；大量LED才开启DMA减轻CPU压力
        }
    };

    // 创建RMT驱动的LED strip实例，生成句柄存入全局变量led_strip
    // 参数1：灯带基础配置；参数2：RMT外设配置；参数3：输出led_strip句柄指针
    ESP_ERROR_CHECK(led_strip_new_rmt_device(&strip_config, &rmt_config, &led_strip));
}

 /** 设置WS2812的颜色
 * @param r    红色值
 * @param g    绿色值
 * @param b    蓝色值
 * @return 无 
*/
void my_led_flash_light(uint8_t r,uint8_t g,uint8_t b)
{
    for (int i = 0; i < 3; i++) {
        ESP_ERROR_CHECK(led_strip_set_pixel(led_strip, i, r, g, b));
    }
    /* Refresh the strip to send data */
    ESP_ERROR_CHECK(led_strip_refresh(led_strip));
}

/**
 * @brief 设置指定位置LED的颜色
 * @param index 位置索引，从0开始
 * @param r     红色值
 * @param g     绿色值
 * @param b     蓝色值
 * @return 无
 */
void my_led_set_pixel(uint8_t index, uint8_t r,uint8_t g,uint8_t b)
{
    ESP_ERROR_CHECK(led_strip_set_pixel(led_strip, index, r, g, b));
}

/**
 * @brief 刷新WS2812
 * @param 无
 * @return 无
 */
void my_led_refresh(void)
{
    ESP_ERROR_CHECK(led_strip_refresh(led_strip));
}

/**
 * @brief 清除WS2812
 * @param 无
 * @return 无
 */
void my_led_flash_clear(void)
{
    led_strip_clear(led_strip);
}