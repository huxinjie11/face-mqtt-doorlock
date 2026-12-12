set(src_dirs WS2812_LED WIFI AUDIO I2C XL9555)
set(include_dirs WS2812_LED WIFI AUDIO I2C XL9555)
set(requires driver esp_wifi esp_driver_gpio espressif__led_strip esp_driver_i2c esp_driver_i2s)
set(priv_requires esp_event esp_netif nvs_flash)
idf_component_register(SRC_DIRS ${src_dirs}
                    INCLUDE_DIRS ${include_dirs}
                    REQUIRES ${requires}
                    PRIV_REQUIRES ${priv_requires})
