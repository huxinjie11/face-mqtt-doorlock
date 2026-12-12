#include <string.h>
#include "xl9555.h"
#include "i2c.h"
#include "esp_log.h"
#include "esp_check.h"

static const char *TAG = "xl9555";
static i2c_master_dev_handle_t s_dev = NULL;
static uint16_t s_out_shadow = 0x0000;      /* 输出寄存器影子, 避免用输入值当输出基值 */

/* I2C 读 XL9555 输入寄存器（一次拿到 16 位 IO 状态）。 */
esp_err_t xl9555_read_byte(uint8_t *data, size_t len)
{
    if (s_dev == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    uint8_t reg_addr = XL9555_INPUT_PORT0_REG;
    return i2c_master_transmit_receive(s_dev, &reg_addr, 1, data, len, -1);
}

/* 向 XL9555 指定寄存器写数据（方向寄存器 / 输出寄存器）。 */
esp_err_t xl9555_write_reg(uint8_t reg, const uint8_t *data, size_t len)
{
    if (s_dev == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (len > 2) {
        return ESP_ERR_INVALID_ARG;
    }
    uint8_t buf[3];
    buf[0] = reg;
    memcpy(buf + 1, data, len);
    return i2c_master_transmit(s_dev, buf, len + 1, 500);
}

/* 读某个 IO 引脚电平（按位掩码）。 */
int xl9555_pin_read(uint16_t pin)
{
    uint8_t r_data[2] = {0, 0};
    if (xl9555_read_byte(r_data, 2) != ESP_OK) {
        return 0;
    }
    uint16_t reg = (uint16_t)((r_data[1] << 8) | r_data[0]);
    return (reg & pin) ? 1 : 0;
}

/* 写某个 IO 引脚：基于输出影子寄存器整字写回，返回新的输出值。 */
uint16_t xl9555_pin_write(uint16_t pin, int val)
{
    if (val) {
        s_out_shadow |= pin;
    } else {
        s_out_shadow &= (uint16_t)(~pin);
    }
    uint8_t w_data[2] = { (uint8_t)(s_out_shadow & 0xFF), (uint8_t)((s_out_shadow >> 8) & 0xFF) };
    if (xl9555_write_reg(XL9555_OUTPUT_PORT0_REG, w_data, 2) != ESP_OK) {
        ESP_LOGE(TAG, "write output reg failed");
    }
    return s_out_shadow;
}

/* 配置 IO 方向：1=输入，0=输出（本项目只把 P0_0 SPK_EN 设为输出）。 */
esp_err_t xl9555_io_config(uint16_t config_value)
{
    uint8_t data[2] = { (uint8_t)(config_value & 0xFF), (uint8_t)((config_value >> 8) & 0xFF) };
    esp_err_t err = xl9555_write_reg(XL9555_CONFIG_PORT0_REG, data, 2);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "io config 0x%04X failed: %d", config_value, err);
        return err;
    }
    ESP_LOGI(TAG, "io config 0x%04X ok (1=input, 0=output)", config_value);
    return ESP_OK;
}

/* 初始化 XL9555：探测地址 0x20 -> 设方向 -> 输出全部清零。 */
esp_err_t xl9555_init(void)
{
    /* 1. 扩展总线 (幂等) */
    ESP_RETURN_ON_ERROR(bsp_i2c_init(BSP_I2C_BUS_EXPAND), TAG, "i2c expand bus init failed");

    /* 2. 注册设备 (幂等: 已注册则跳过) */
    if (s_dev == NULL) {
        i2c_device_config_t dev_cfg = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address  = XL9555_ADDR,
            .scl_speed_hz    = BSP_I2C_FREQ_HZ,
        };
        ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(bsp_i2c_get_handle(BSP_I2C_BUS_EXPAND),
                                                      &dev_cfg, &s_dev),
                            TAG, "add xl9555 device failed");
    }

    /* 3. 读一次输入寄存器, 清中断标志 */
    uint8_t r_data[2] = {0, 0};
    xl9555_read_byte(r_data, 2);

    /* 4. 方向配置: 只有 SPK_EN(P0_0) 设为输出, 其余保持输入, 避免误驱动别的外设 */
    ESP_RETURN_ON_ERROR(xl9555_io_config((uint16_t)(~SPK_EN_IO) & 0xFFFF), TAG, "io config failed");

    /* 5. 输出寄存器清零(功放先关闭), 后续由 door_ctrl 打开 */
    xl9555_pin_write(0xFFFF, 0);
    s_out_shadow = 0x0000;

    ESP_LOGI(TAG, "ready (addr 0x%02X), SPK_EN 已配置为输出且默认关闭", XL9555_ADDR);
    return ESP_OK;
}
