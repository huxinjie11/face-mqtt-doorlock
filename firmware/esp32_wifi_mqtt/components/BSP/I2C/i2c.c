#include "i2c.h"
#include "esp_log.h"
#include "esp_check.h"

static const char *TAG = "bsp_i2c";

static const struct {
    i2c_port_t port;
    int        scl;
    int        sda;
} s_bus_cfg[BSP_I2C_BUS_MAX] = {
    [BSP_I2C_BUS_EXPAND] = { .port = BSP_I2C_EXPAND_PORT, .scl = BSP_I2C_EXPAND_SCL_IO, .sda = BSP_I2C_EXPAND_SDA_IO },
    [BSP_I2C_BUS_TOUCH]  = { .port = BSP_I2C_TOUCH_PORT,  .scl = BSP_I2C_TOUCH_SCL_IO,  .sda = BSP_I2C_TOUCH_SDA_IO  },
};

static i2c_master_bus_handle_t s_bus[BSP_I2C_BUS_MAX] = { NULL };

/* 初始化指定 I2C 总线（主机模式、400kHz）。 */
esp_err_t bsp_i2c_init(bsp_i2c_bus_t bus)
{
    if (bus < 0 || bus >= BSP_I2C_BUS_MAX) {
        return ESP_ERR_INVALID_ARG;
    }
    /* 幂等: 总线已创建则直接返回 */
    if (s_bus[bus]) {
        return ESP_OK;
    }

    i2c_master_bus_config_t bus_cfg = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .i2c_port = s_bus_cfg[bus].port,
        .sda_io_num = s_bus_cfg[bus].sda,
        .scl_io_num = s_bus_cfg[bus].scl,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&bus_cfg, &s_bus[bus]),
                        TAG, "create i2c bus %d failed", bus);

    ESP_LOGI(TAG, "bus%d (i2c%d) ready, scl=%d sda=%d @%dkHz", bus,
             s_bus_cfg[bus].port, s_bus_cfg[bus].scl, s_bus_cfg[bus].sda,
             BSP_I2C_FREQ_HZ / 1000);
    return ESP_OK;
}

/* 取已初始化的 I2C 总线句柄，供 XL9555 等设备复用。 */
i2c_master_bus_handle_t bsp_i2c_get_handle(bsp_i2c_bus_t bus)
{
    if (bus < 0 || bus >= BSP_I2C_BUS_MAX) {
        return NULL;
    }
    return s_bus[bus];
}
