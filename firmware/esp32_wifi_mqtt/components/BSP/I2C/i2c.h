#ifndef BSP_I2C_H
#define BSP_I2C_H

#include "driver/i2c_master.h"
#include "esp_err.h"

/* ==================== 板载 I2C 总线配置 (引脚集中在此) ====================
 * 扩展总线: I2C_NUM_1, SCL=IO11, SDA=IO10 -> XL9555 (喇叭使能/背光/触摸复位)
 * 触摸总线: I2C_NUM_0, SCL=IO12, SDA=IO13 -> FT6336U (本项目不用, 保留定义)
 * 两条不同引脚的线不能共用同一个控制器实例 */
typedef enum {
    BSP_I2C_BUS_EXPAND = 0,     /* IO 扩展总线 (XL9555) */
    BSP_I2C_BUS_TOUCH,          /* 触摸总线 (FT6336U) */
    BSP_I2C_BUS_MAX,
} bsp_i2c_bus_t;

#define BSP_I2C_EXPAND_PORT     I2C_NUM_1
#define BSP_I2C_EXPAND_SCL_IO   11
#define BSP_I2C_EXPAND_SDA_IO   10

#define BSP_I2C_TOUCH_PORT      I2C_NUM_0
#define BSP_I2C_TOUCH_SCL_IO    12
#define BSP_I2C_TOUCH_SDA_IO    13

#define BSP_I2C_FREQ_HZ         400000      /*!< 两条总线速率 400kHz */

/**
 * @brief 初始化指定的板载 I2C 总线 (幂等: 重复调用直接返回成功)
 * @param bus 总线选择
 * @return ESP_OK 成功
 */
esp_err_t bsp_i2c_init(bsp_i2c_bus_t bus);

/**
 * @brief 获取指定总线的句柄 (须先 bsp_i2c_init 该总线成功)
 */
i2c_master_bus_handle_t bsp_i2c_get_handle(bsp_i2c_bus_t bus);

#endif
