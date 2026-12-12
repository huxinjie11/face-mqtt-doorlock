set(src_dirs ONENET utils)
set(include_dirs ONENET utils)
set(requires mqtt esp-tls mbedtls esp_event json)
set(priv_requires esp_driver_ledc BSP)
idf_component_register(SRC_DIRS ${src_dirs}
                        INCLUDE_DIRS ${include_dirs}
                        REQUIRES ${requires}
                        PRIV_REQUIRES ${priv_requires})