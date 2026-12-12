#ifndef __DOOR_MQTT_H__
#define __DOOR_MQTT_H__

/* ==================== 门锁专用 MQTT (局域网自建 mosquitto) ====================
 * 与 OneNET 那条链路完全独立: OneNET 保持原样(云端示例), 这里只负责 PC -> 板子
 *
 * 【必须改】DOOR_BROKER_URI 里的 IP 换成"跑 mosquitto 那台电脑"的局域网 IP
 *   查看方法: 在 PC 上执行  ipconfig  , 找"以太网/WLAN"的 IPv4 地址
 *   例: mqtt://192.168.10.18:1883
 *
 * 主题约定:
 *   PC  -> 板子   door/cmd       {"cmd":"unlock","name":"xin","score":0.83}
 *   板子 -> PC    door/status    {"event":"accepted","ok":true}
 *   板子 -> PC    door/online    online / offline (LWT 遗嘱, 掉线自动置 offline)
 */
#define DOOR_BROKER_URI         "mqtt://192.168.111.108:1883"
#define DOOR_CLIENT_ID          "esp32-door"

#define DOOR_TOPIC_CMD          "door/cmd"
#define DOOR_TOPIC_STATUS       "door/status"
#define DOOR_TOPIC_ONLINE       "door/online"

/**
 * @brief 启动门锁 MQTT 客户端 (WiFi 连上之后调用)
 */
void door_mqtt_start(void);

/**
 * @brief 发布一条门锁状态
 */
void door_mqtt_publish_status(const char *json);

#endif
