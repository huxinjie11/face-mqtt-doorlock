#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "wifi_manager.h"
#include "onenet_mqtt.h"
#include "onenet_dm.h"
#include "door_ctrl.h"
#include "door_mqtt.h"
#include "esp_log.h"
#include "nvs_flash.h"

#define TAG     "MAIN"

#define EV_WIFI_CONNECTED_BIT   (1<<0)          // wifi连接成功事件位
/* WiFi 账号不随仓库发布：把 main/wifi_credentials.h.example 复制成
 * main/wifi_credentials.h 并填入自己的 SSID / 密码（该文件已被 .gitignore 忽略） */
#if __has_include("wifi_credentials.h")
#include "wifi_credentials.h"
#else
#warning "缺少 main/wifi_credentials.h，使用占位 WiFi 账号"
#define DEFAULT_WIFI_SSID       "your-ssid"
#define DEFAULT_WIFI_PASSWORD   "your-password"
#endif

/* 开机自检: 上电后自动走一遍"灯亮 + 播报开锁成功", 用于验证喇叭链路
 * 验证通过后改成 0, 否则每次上电都会响一声 */
#define DOOR_SELFTEST_ON_BOOT   0

static EventGroupHandle_t s_wifi_ev;            // wifi连接状态事件组

/**
 * wifi事件回调函数
 * @param ev wifi事件
 * @return 无
 * @note 回调运行在esp_event任务中, 只做置位, 不执行耗时操作
 */
/* WiFi 状态回调：连上后置位事件组，断开则打印原因等待自动重连。 */
void wifi_state_handler(WIFI_STATE ev)
{
    if(ev == WIFI_STATE_CONNECTED)
    {
        xEventGroupSetBits(s_wifi_ev, EV_WIFI_CONNECTED_BIT);
    }
}

/* 应用入口：初始化 NVS/门锁资源 -> 连 WiFi -> 等连上 -> 启动 OneNET 与门锁 MQTT（可选开机自检）。 */
void app_main(void)
{
    /*1. NVS初始化(WIFI底层驱动有用到NVS, 所以这里要初始化)*/
    nvs_flash_init();

    /*1.5 物模型外设初始化(LEDC PWM通道/WS2812), 必须在MQTT回调使用它们之前调用*/
    onenet_dm_init();

    /*1.6 门锁执行层: 蓝灯 + XL9555(功放使能) + I2S 喇叭 + door_task
     *    放在 onenet_dm_init 之后: 两者都配 GPIO15 的 LEDC, 后配置的通道生效 */
    door_ctrl_init();

#if DOOR_SELFTEST_ON_BOOT
    ESP_LOGI(TAG, "开机自检: 触发一次开锁动作(灯亮+语音)");
    door_unlock();
#endif

    /*2. 创建事件组, 用于同步wifi连接状态*/
    s_wifi_ev = xEventGroupCreate();

    /*3. 初始化WIFI驱动并连接*/
    wifi_manager_init(wifi_state_handler);
    wifi_manager_connect(DEFAULT_WIFI_SSID, DEFAULT_WIFI_PASSWORD);

    /*4. 等待wifi连接成功事件, 再启动onenet连接*/
    EventBits_t bits = xEventGroupWaitBits(s_wifi_ev, EV_WIFI_CONNECTED_BIT,
                                           pdTRUE, pdFALSE, portMAX_DELAY);
    if(bits & EV_WIFI_CONNECTED_BIT)
    {
        ESP_LOGI(TAG, "wifi connected, start onenet mqtt");
        onenet_mqtt_init();

        /* 门锁专用链路: PC(识别程序) -> 本地 mosquitto -> 板子 */
        ESP_LOGI(TAG, "start door mqtt (local mosquitto)");
        door_mqtt_start();
    }

    /*5. 主循环: MQTT连接成功后, 每5秒上报一次属性(测试用)*/
    while(1)
    {
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}
