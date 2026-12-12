idf_component_register(SRCS "door_ctrl.c"
                       INCLUDE_DIRS "."
                       REQUIRES BSP esp_driver_ledc esp_driver_gpio
                       EMBED_FILES "unlock_voice.pcm")
