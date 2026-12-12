#include "onenet_mqtt.h"
#include <string.h>
#include <stdio.h>
#include "esp_log.h"
#include "mqtt_client.h"
#include "mbedtls/base64.h"
#include "mbedtls/md.h"
#include "dev_token.h"
#include "cJSON.h"
#include "onenet_dm.h"

static const char *TAG = "ONENET_MQTT";
static esp_mqtt_client_handle_t s_client = NULL;
static bool s_connected = false;
static void onenet_property_ack(const char *id, int code, const char *message);

/* token有效期(2030-01-01 00:00:00), 需大于当前时间 */
#define ONENET_TOKEN_EXPIRE_TIME    1893456000
/* 签名算法字符串, 与哈希方式保持一致 */
#define ONENET_SIG_METHOD           "sha256"
/* token版本号, OneNET固定值 */
#define ONENET_TOKEN_VERSION        "2018-10-31"

/**
 * @brief 生成token
 * @param out 生成token的输出缓冲区
 * @param out_len 输出缓冲区长度
 * @note 算法参考OneNET官方dev_token.c:
 *       sign = base64(hmac_sha256(base64decode(key), StringForSignature))
 *       StringForSignature = et + '\n' + method + '\n' + res + '\n' + version
 * @note 当前已改用dev_token.c中的dev_token_generate(), 此函数保留备用
 */
__attribute__((unused))
static void onenet_gen_token(char *out, size_t out_len)
{
    /*1. 拼接资源路径 res = products/{pid}/devices/{dev} */
    char res[128];
    snprintf(res, sizeof(res), "products/%s/devices/%s",
             ONENET_PRODUCT_ID, ONENET_DEVICE_NAME);

    /*2. Base64解码设备密钥, 得到原始key */
    unsigned char key[128] = {0};
    size_t key_len = 0;
    mbedtls_base64_decode(key, sizeof(key), &key_len,
                          (const unsigned char *)ONENET_DEVICE_KEY,
                          strlen(ONENET_DEVICE_KEY));

    /*3. 拼接签名原文: et\nmethod\nres\nversion */
    char str_for_sig[256];
    snprintf(str_for_sig, sizeof(str_for_sig), "%d\n%s\n%s\n%s",
             ONENET_TOKEN_EXPIRE_TIME, ONENET_SIG_METHOD,
             res, ONENET_TOKEN_VERSION);

    /*4. 计算HMAC-SHA256 */
    unsigned char hmac[32] = {0};
    const mbedtls_md_info_t *md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    mbedtls_md_hmac(md, key, key_len,
                    (const unsigned char *)str_for_sig, strlen(str_for_sig),
                    hmac);

    /*5. 对HMAC结果做Base64编码, 得到sign */
    unsigned char sign_b64[64] = {0};
    size_t sign_len = 0;
    mbedtls_base64_encode(sign_b64, sizeof(sign_b64), &sign_len,
                          hmac, sizeof(hmac));
    sign_b64[sign_len] = '\0';

    /*6. 拼接token, res中的'/'需URL编码为%2F */
    snprintf(out, out_len,
             "version=%s&res=products%%2F%s%%2Fdevices%%2F%s"
             "&et=%d&method=%s&sign=%s",
             ONENET_TOKEN_VERSION, ONENET_PRODUCT_ID, ONENET_DEVICE_NAME,
             ONENET_TOKEN_EXPIRE_TIME, ONENET_SIG_METHOD, sign_b64);
}

/**
 * @brief MQTT事件回调函数
 * @param args 回调函数参数
 * @param base 事件类型
 * @param event_id 事件ID
 * @param event_data 事件数据
 */
static void mqtt_event_cb(void *args, esp_event_base_t base, int32_t event_id, void *event_data)
{
    /*1. 获取事件 */
    esp_mqtt_event_handle_t event = (esp_mqtt_event_handle_t)event_data;
    switch ((esp_mqtt_event_id_t)event->event_id) {
        case MQTT_EVENT_CONNECTED:                                  // 连接成功
            ESP_LOGI(TAG, "MQTT Connected to OneNET");
            s_connected = true;
            // 订阅主题
            onenet_mqtt_subscribe();

            // 发布消息, 连接成功后立即上报一次属性, 便于调试
            cJSON *property_js = onenet_property_upload_dm();
            char *data = cJSON_PrintUnformatted(property_js);
            onenet_mqtt_publish(data);
            cJSON_free(data);                                       // 释放cJSON_PrintUnformatted分配的内存
            cJSON_Delete(property_js);                              // 释放cJSON_CreateObject分配的内存
            break;

        case MQTT_EVENT_DISCONNECTED:                               // 断开连接
            ESP_LOGI(TAG, "MQTT Disconnected from OneNET");
            s_connected = false;
            break;

        case MQTT_EVENT_SUBSCRIBED:                                 // 收到订阅消息ACK, 此消息在订阅主题后会收到, 可用于确认订阅成功
            ESP_LOGI(TAG, "Onenet mqtt subscribed ack, msg_id=%d", event->msg_id);
            break;
        
        case MQTT_EVENT_UNSUBSCRIBED:                               // 收到取消订阅消息ACK, 此消息在取消订阅主题后会收到, 可用于确认取消订阅成功
            ESP_LOGI(TAG, "Onenet mqtt unsubscribed ack, msg_id=%d", event->msg_id);
            break;

        case MQTT_EVENT_DATA:                                       // 收到消息
            ESP_LOGI(TAG, "RX topic=%.*s", event->topic_len, event->topic);
            ESP_LOGI(TAG, "RX data=%.*s", event->data_len, event->data);
            /* TODO: 用cJSON解析, 执行控制后回复 set_reply */
            if(strstr(event->topic, "/property/set")){                                  // 判断是否为下行设置属性主题
                printf("Received property set message: %.*s\n", event->data_len, event->data);
                cJSON *property_js = cJSON_Parse(event->data);
                cJSON *id_js = cJSON_GetObjectItem(property_js, "id");                  // 获取id
                ESP_LOGI(TAG, "property set id=%s", cJSON_GetStringValue(id_js));
                if(id_js != NULL){
                    onenet_property_handle(property_js);                                // 处理下行设置属性消息
                    //返回ACK
                    onenet_property_ack(cJSON_GetStringValue(id_js), 200, "success");   // 回复ACK
                }
                cJSON_Delete(property_js);                              // 释放cJSON_Parse分配的内存
            }
            break;
        case MQTT_EVENT_ERROR:                                        // 错误事件
            ESP_LOGE(TAG, "MQTT_EVENT_ERROR");
            break;

        default:
            break;
    }
}

/**
 * @brief 初始化MQTT
 * @return esp_err_t 初始化结果
 * @note 需在wifi连接成功后调用
 */
esp_err_t onenet_mqtt_init(void)
{
    /*1. 生成token(必须为static, 因为配置结构体只保存指针) */
    static char token[256];
    /* 使用OneNET官方dev_token.c中的函数生成token */
    dev_token_generate((uint8_t *)token, SIG_METHOD_SHA256, ONENET_TOKEN_EXPIRE_TIME,
                       (const uint8_t *)ONENET_PRODUCT_ID,
                       (const uint8_t *)ONENET_DEVICE_NAME,
                       (const uint8_t *)ONENET_DEVICE_KEY);

    /*2. 配置MQTT客户端 */
    esp_mqtt_client_config_t mqtt_cfg = {0};
    /* 连接地址, 注意必须带 "mqtt://" 前缀 */
    mqtt_cfg.broker.address.uri = "mqtt://" ONENET_MQTT_HOST;
    /* 端口号 */
    mqtt_cfg.broker.address.port = ONENET_MQTT_PORT;
    /* client id 用设备名称 */
    mqtt_cfg.credentials.client_id = ONENET_DEVICE_NAME;
    /* 用户名用产品id */
    mqtt_cfg.credentials.username = ONENET_PRODUCT_ID;
    /* 密码用token */
    mqtt_cfg.credentials.authentication.password = token;
    /* 心跳保活时间 */
    mqtt_cfg.session.keepalive = 60;

    /*3. 打印鉴权信息, 便于调试 */
    ESP_LOGI(TAG, "onenet connect->clientId:%s, username:%s, password:%s",
             mqtt_cfg.credentials.client_id,
             mqtt_cfg.credentials.username,
             mqtt_cfg.credentials.authentication.password);

    /*4. 创建客户端并注册事件回调 */
    s_client = esp_mqtt_client_init(&mqtt_cfg);
    if (s_client == NULL) {
        ESP_LOGE(TAG, "mqtt client init failed");
        return ESP_FAIL;
    }
    esp_mqtt_client_register_event(s_client, ESP_EVENT_ANY_ID, mqtt_event_cb, s_client);

    /*5. 启动连接(内部会创建mqtt任务) */
    return esp_mqtt_client_start(s_client);
}

/**
 * @brief 订阅MQTT主题
 * @return esp_err_t 订阅结果
 * @note 需在MQTT连接成功后调用, 这里订阅了2个主题:
 *       1. 上报属性回复主题: $sys/{product_id}/{device_name}/thing/property/post/set_reply
 *       2. 下行设置属性主题: $sys/{product_id}/{device_name}/thing/property/set
 */
esp_err_t onenet_mqtt_subscribe(void)
{
    if (s_client == NULL) {
        ESP_LOGE(TAG, "mqtt client not initialized");
        return ESP_FAIL;
    }
    
    char topic[128];
    //订阅上报属性回复主题
    snprintf(topic, sizeof(topic), "$sys/%s/%s/thing/property/post/set_reply", 
             ONENET_PRODUCT_ID, ONENET_DEVICE_NAME);
    ESP_LOGI(TAG, "Subscribing to topic: %s", topic);
    esp_mqtt_client_subscribe_single(s_client, topic, 0);          // 设置订阅topic的QoS为0    

    //订阅下行设置属性主题
    snprintf(topic, sizeof(topic), "$sys/%s/%s/thing/property/set", 
             ONENET_PRODUCT_ID, ONENET_DEVICE_NAME);
    ESP_LOGI(TAG, "Subscribing to topic: %s", topic);
    return esp_mqtt_client_subscribe_single(s_client, topic, 0);          // 设置订阅topic的QoS为0

    // return ESP_OK;
}

/**
 * @brief 发布MQTT消息
 * @param data 要发布的消息
 * @return esp_err_t 发布结果
 * @note 需在MQTT连接成功后调用, 发布主题为: $sys/{product_id}/{device_name}/thing/property/post
 *       发布消息格式为: {"id": 12345, "version": "1.0", "params": {"temperature": 25.5, "humidity": 50}}
 */
esp_err_t onenet_mqtt_publish(const char *data)
{
    if (s_client == NULL) {
        ESP_LOGE(TAG, "mqtt client not initialized");
        return ESP_FAIL;
    }

    char topic[128];
    snprintf(topic, sizeof(topic), "$sys/%s/%s/thing/property/post", 
             ONENET_PRODUCT_ID, ONENET_DEVICE_NAME);
    ESP_LOGI(TAG, "Publishing to topic: %s", topic);
    return esp_mqtt_client_publish(s_client, topic, data, strlen(data), 0, 0);          // 设置发布topic的QoS为0
    // return ESP_OK;
}

/**
 * @brief 处理MQTT下行设置属性回复消息
 * @param id 消息ID
 * @param code 响应码
 * @param message 响应消息
 */
static void onenet_property_ack(const char *id, int code, const char *message)
{
    char topic[128];
    snprintf(topic, sizeof(topic), "$sys/%s/%s/thing/property/set_reply", 
             ONENET_PRODUCT_ID, ONENET_DEVICE_NAME);

    cJSON *reply_js = cJSON_CreateObject();
    cJSON_AddStringToObject(reply_js, "id", id);
    cJSON_AddNumberToObject(reply_js, "code", code);
    cJSON_AddStringToObject(reply_js, "message", message);

    char *data = cJSON_PrintUnformatted(reply_js);
    esp_mqtt_client_publish(s_client, topic, data, strlen(data), 0, 0);
    cJSON_free(data);
    cJSON_Delete(reply_js);
}

/**
 * @brief 检查MQTT是否连接
 * @return bool 是否连接 true:已连接 false:未连接
 */
bool onenet_mqtt_is_connected(void)
{
    return s_connected;             // TODO: 检查连接状态
}

/**
 * @brief 释放MQTT资源
 * @note 释放资源后需要重新调用onenet_mqtt_init()重新初始化
 */
void onenet_mqtt_deinit(void)
{
    if(s_client != NULL) {
        esp_mqtt_client_stop(s_client);
        esp_mqtt_client_destroy(s_client);
        s_client = NULL;
    }
    s_connected = false;
    ESP_LOGI(TAG, "mqtt deinit success");
}

