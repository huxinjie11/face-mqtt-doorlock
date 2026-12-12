idf_component_register(SRCS "door_mqtt.c"
                       INCLUDE_DIRS "."
                       REQUIRES mqtt json DOOR_CTRL)
