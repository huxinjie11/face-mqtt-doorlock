#ifndef __ONENET_MQTT_H__
#define __ONENET_MQTT_H__

#include "esp_err.h"
#include <stdbool.h>

/*=====onenet平台参数: 请替换为你自己的设备信息 =======*/
#define ONENET_PRODUCT_ID "GiXHfLef7X"
#define ONENET_DEVICE_NAME "esp32_led"
#define ONENET_DEVICE_KEY "ck1CalN1cU9yQjdmUkRsTFlpOENuYTNRc3dsbVVJVnU="
#define ONENET_MQTT_HOST "mqtts.heclouds.com"
#define ONENET_MQTT_PORT 1883


// static void onenet_gen_token(char *out, size_t out_len);
// static void mqtt_event_cb(void *args, esp_event_base_t *base, int32_t event_id, void *event_data);

/* 初始化并启动 MQTT 客户端（内部会生成 token 并连接） */
esp_err_t onenet_mqtt_init(void);
/* 订阅主题 */
esp_err_t onenet_mqtt_subscribe(void);
/* 上报事件, 发布MQTT消息 */
esp_err_t onenet_mqtt_publish(const char *data);
/* 查询连接状态 */
bool onenet_mqtt_is_connected(void);
/* 停止并释放 */
void onenet_mqtt_deinit(void);

#endif  //__ONENET_MQTT_H__