#ifndef __XL9555_H__
#define __XL9555_H__

/* XL9555 = 16 位 I2C IO 扩展 (TCA9555 兼容), 7 位地址 0x20
 * 寄存器:
 *   0x00/0x01 输入电平   P0/P1
 *   0x02/0x03 输出电平   P0/P1
 *   0x06/0x07 方向配置   P0/P1 (某位=1 为输入, =0 为输出)
 * 本板只用到 P0_0 -> SPK_EN (NS4168 功放使能, 高电平有效) */

#include "esp_err.h"

#define XL9555_ADDR 0x20

#define XL9555_INPUT_PORT0_REG      0x00
#define XL9555_INPUT_PORT1_REG      0x01
#define XL9555_OUTPUT_PORT0_REG     0x02
#define XL9555_OUTPUT_PORT1_REG     0x03
#define XL9555_INVERSION_PORT0_REG  0x04
#define XL9555_INVERSION_PORT1_REG  0x05
#define XL9555_CONFIG_PORT0_REG     0x06
#define XL9555_CONFIG_PORT1_REG     0x07

/* 与原理图严格对应的位定义 */
#define SPK_EN_IO        0x0001    /* P0_0 输出: 喇叭(NS4168)使能 */
#define LCD_RST_IO       0x0800    /* P1_3 输出: LCD 复位  (本项目未用) */
#define LCD_BL_IO        0x0400    /* P1_2 输出: LCD 背光  (本项目未用) */
#define TP_RST_IO        0x0100    /* P1_0 输出: 触摸复位 (本项目未用) */

esp_err_t xl9555_init(void);
esp_err_t xl9555_read_byte(uint8_t *data, size_t len);
esp_err_t xl9555_write_reg(uint8_t reg, const uint8_t *data, size_t len);

/** @brief 读某个 IO 的输入电平, 返回 0/1 */
int xl9555_pin_read(uint16_t pin);

/** @brief 置某个 IO 的输出电平(写影子寄存器后整字下发), 返回当前 16 位输出值 */
uint16_t xl9555_pin_write(uint16_t pin, int val);

/** @brief 配置方向: 某位=1 输入, =0 输出 */
esp_err_t xl9555_io_config(uint16_t config_value);

#endif
