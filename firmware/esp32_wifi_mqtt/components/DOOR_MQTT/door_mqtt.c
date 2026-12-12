#include "door_mqtt.h"
#include <string.h>
#include <stdio.h>
#include "esp_log.h"
#include "mqtt_client.h"
#include "cJSON.h"
#include "door_ctrl.h"

static const char *TAG = "DOOR_MQTT";
static esp_mqtt_client_handle_t s_client = NULL;

/* ==================== 上行状态 ==================== */
/* 向 door/status 发一条回执 JSON（event/ok/extra）。 */
static void publish_status(const char *event, int ok, const char *extra)
{
    if (s_client == NULL) {
        return;
    }
    char buf[128];
    snprintf(buf, sizeof(buf), "{\"event\":\"%s\",\"ok\":%s%s%s}",
             event, ok ? "true" : "false",
             extra ? "," : "", extra ? extra : "");
    esp_mqtt_client_publish(s_client, DOOR_TOPIC_STATUS, buf, 0, 1, 0);
    ESP_LOGI(TAG, "上行 %s: %s", DOOR_TOPIC_STATUS, buf);
}

/* ==================== 下行命令解析 ==================== */
/* 解析 door/cmd：支持 JSON 与纯文本 unlock，另支持 say（只播报）和 ping。 */
static void handle_cmd(const char *payload)
{
    /* 1. 纯文本命令: mosquitto_pub -t door/cmd -m unlock 也能用 */
    if (strstr(payload, "unlock") != NULL && payload[0] != '{') {
        ESP_LOGI(TAG, "[命令] 纯文本 unlock");
        door_unlock();
        publish_status("accepted", 1, "\"cmd\":\"unlock\"");
        return;
    }

    /* 2. JSON 命令 */
    cJSON *root = cJSON_Parse(payload);
    if (root == NULL) {
        ESP_LOGW(TAG, "命令不是合法 JSON, 已忽略: %s", payload);
        return;
    }

    cJSON *cmd = cJSON_GetObjectItem(root, "cmd");
    if (cJSON_IsString(cmd) && strcmp(cmd->valuestring, "unlock") == 0) {
        cJSON *name  = cJSON_GetObjectItem(root, "name");
        cJSON *score = cJSON_GetObjectItem(root, "score");
        ESP_LOGI(TAG, "[命令] unlock  name=%s  score=%.3f",
                 (cJSON_IsString(name) ? name->valuestring : "-"),
                 (cJSON_IsNumber(score) ? score->valuedouble : 0.0));
        door_unlock();
        publish_status("accepted", 1, "\"cmd\":\"unlock\"");
    } else if (cJSON_IsString(cmd) && strcmp(cmd->valuestring, "say") == 0) {
        ESP_LOGI(TAG, "[命令] say (只播报)");
        door_voice_say_unlock();
        publish_status("accepted", 1, "\"cmd\":\"say\"");
    } else if (cJSON_IsString(cmd) && strcmp(cmd->valuestring, "ping") == 0) {
        publish_status("pong", 1, NULL);
    } else {
        ESP_LOGW(TAG, "未知 cmd, 已忽略");
        publish_status("error", 0, "\"reason\":\"unknown_cmd\"");
    }
    cJSON_Delete(root);
}

/* ==================== 事件回调 ==================== */
/* esp-mqtt 事件处理：连接成功确认订阅、收到数据交给 handle_cmd、掉线提示重连。 */
static void mqtt_event_handler(void *arg, esp_event_base_t base, int32_t event_id, void *event_data)
{
    esp_mqtt_event_handle_t e = (esp_mqtt_event_handle_t)event_data;

    switch ((esp_mqtt_event_id_t)event_id) {
    case MQTT_EVENT_CONNECTED:
        ESP_LOGI(TAG, "已连上 broker: %s", DOOR_BROKER_URI);
        esp_mqtt_client_subscribe(s_client, DOOR_TOPIC_CMD, 1);
        esp_mqtt_client_publish(s_client, DOOR_TOPIC_ONLINE, "online", 0, 1, 1);
        ESP_LOGI(TAG, "已订阅 %s (QoS1)", DOOR_TOPIC_CMD);
        break;

    case MQTT_EVENT_DISCONNECTED:
        ESP_LOGW(TAG, "与 broker 断开, esp-mqtt 会自动重连");
        break;

    case MQTT_EVENT_SUBSCRIBED:
        ESP_LOGI(TAG, "订阅成功, msg_id=%d", e->msg_id);
        break;

    case MQTT_EVENT_DATA: {
        /* 注意: 回调里只做投递和轻量解析, 播报/舵机都在 door_task 里做 */
        char buf[192];
        int len = (e->data_len < (int)sizeof(buf) - 1) ? e->data_len : (int)sizeof(buf) - 1;
        memcpy(buf, e->data, len);
        buf[len] = '\0';
        ESP_LOGI(TAG, "收到 [%.*s] %s", e->topic_len, e->topic, buf);
        handle_cmd(buf);
        break;
    }

    case MQTT_EVENT_ERROR:
        if (e->error_handle && e->error_handle->error_type == MQTT_ERROR_TYPE_TCP_TRANSPORT) {
            ESP_LOGE(TAG, "TCP 层错误 (broker 没开? IP 不对?) errno=%d",
                     e->error_handle->connect_return_code);
        }
        break;

    default:
        break;
    }
}

/* 对外接口：把调用方给的 JSON 原样发到 door/status。 */
void door_mqtt_publish_status(const char *json)
{
    if (s_client && json) {
        esp_mqtt_client_publish(s_client, DOOR_TOPIC_STATUS, json, 0, 1, 0);
    }
}

/* 创建并启动门锁 MQTT 客户端：client_id=esp32-door、QoS1、LWT 遗嘱 offline。 */
void door_mqtt_start(void)
{
    if (s_client != NULL) {
        ESP_LOGW(TAG, "已经启动过了");
        return;
    }

    esp_mqtt_client_config_t cfg = {
        .broker.address.uri = DOOR_BROKER_URI,
        .credentials.client_id = DOOR_CLIENT_ID,
        .session.keepalive = 30,
        .session.last_will.topic = DOOR_TOPIC_ONLINE,
        .session.last_will.msg = "offline",
        .session.last_will.msg_len = 7,
        .session.last_will.qos = 1,
        .session.last_will.retain = 1,
        .network.reconnect_timeout_ms = 2000,
    };

    s_client = esp_mqtt_client_init(&cfg);
    if (s_client == NULL) {
        ESP_LOGE(TAG, "客户端创建失败");
        return;
    }
    esp_mqtt_client_register_event(s_client, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL);
    ESP_ERROR_CHECK(esp_mqtt_client_start(s_client));

    ESP_LOGI(TAG, "门锁 MQTT 启动 -> %s (client_id=%s)", DOOR_BROKER_URI, DOOR_CLIENT_ID);
    ESP_LOGI(TAG, "提示: IP 不对会一直重连, 改 door_mqtt.h 里的 DOOR_BROKER_URI 重新编译");
}
