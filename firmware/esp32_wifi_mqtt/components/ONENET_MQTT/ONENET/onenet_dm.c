#include "onenet_dm.h"
#include "driver/ledc.h"
#include "driver/gpio.h"
#include "ws2812_led.h"
#include "esp_log.h"
#include <string.h>

//灯的开关状态
static int led_status = 0;
//保存当前灯的亮度
static int led_brightness = 0;
//保存WS2812的RGB值
static uint8_t ws2812_red = 0;
static uint8_t ws2812_green = 0;
static uint8_t ws2812_blue = 0;

/**
 * @brief 物模型数据初始化
 * @param 无
 * @return 无
 */
void onenet_dm_init(void)
{
    //初始化ws2812
    my_led_flash_init();

    //LED初始化
    ledc_timer_config_t led_timer = 
    {
        .clk_cfg = LEDC_AUTO_CLK,
        .duty_resolution = LEDC_TIMER_12_BIT,   //2^12-1 满占空比为4095
        .freq_hz = 5000,
        .timer_num = LEDC_TIMER_0,
    };
    ledc_timer_config(&led_timer);
    //PWM通道初始化
    ledc_channel_config_t led_channel = 
    {
        .channel = LEDC_CHANNEL_0,
        .duty = 0,
        .gpio_num = GPIO_NUM_15,
        .timer_sel = LEDC_TIMER_0,
    };
    ledc_channel_config(&led_channel);
    //启用渐变功能，如果要调节占空比，必须启用这句
    ledc_fade_func_install(0);
}

/**
 * @brief 处理onenet物模型下行的数据 平台->设备
 * @param property_js 属性JSON对象
 * @return 无
 */
void onenet_property_handle(cJSON* property_js)
{
    cJSON* params_js = cJSON_GetObjectItem(property_js,"params");
    // ESP_LOGI("onenet_dm","params_js:%s",cJSON_Print(params_js));
    if(params_js != NULL)
    {
        cJSON* name_js = params_js->child;
        while(name_js != NULL)
        {
            printf("name_js:%s\n",name_js->string);
            if(strcmp(name_js->string,"LightSwitch") == 0)      // 开关数据
            {
                if(cJSON_IsTrue(name_js)){
                    //开灯
                    led_brightness = 50;
                    led_status = 1;
                    int duty = 50 * 4095 / 100; //计算占空比
                    //设置LED灯光的占占空比
                    ledc_set_duty_and_update(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, duty, 0);
                }else{
                    //关灯
                    led_brightness = 0;
                    led_status = 0;
                    ledc_set_duty_and_update(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, 0, 0);
                }
            }
            else if(strcmp(name_js->string,"Brightness") == 0)      // 亮度数据
            {
                led_brightness = cJSON_GetNumberValue(name_js);
                int duty = led_brightness * 4095 / 100; //计算占空比
                //设置LED灯光的占占空比
                ledc_set_duty_and_update(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, duty, 0);
            }
            else if(strcmp(name_js->string,"RGBColor") == 0)      // RGB数据
            {
                //获取键名为RED的值
                ws2812_red = cJSON_GetNumberValue(cJSON_GetObjectItem(name_js,"Red"));
                //获取键名为GREEN的值
                ws2812_green = cJSON_GetNumberValue(cJSON_GetObjectItem(name_js,"Green"));
                //获取键名为BLUE的值
                ws2812_blue = cJSON_GetNumberValue(cJSON_GetObjectItem(name_js,"Blue"));
                //写入RGB值; 每个灯都一样
                for(int i=0;i<3;i++){
                    // ws2812_write(ws2812_handle,i,ws2812_red,ws2812_green,ws2812_blue);
                    my_led_flash_light(ws2812_red,ws2812_green,ws2812_blue);
                }
            }
            name_js = name_js->next;
        }
    }
}

/**
 * @brief 上传物模型数据到平台 设备->平台
 * @param 无
 * @return 属性JSON对象
 */
cJSON* onenet_property_upload_dm(void)
{
    cJSON* root = cJSON_CreateObject();                 // 创建根对象
    cJSON_AddStringToObject(root, "id", "123");         // 添加id字段
    cJSON_AddStringToObject(root, "version", "1.0");    // 添加version字段
    cJSON* params = cJSON_AddObjectToObject(root, "params"); // 添加params字段
    
    // 添加LightSwitch字段, 开关值为true/false
    cJSON* light_switch = cJSON_AddObjectToObject(params, "LightSwitch");
    cJSON_AddBoolToObject(light_switch, "value", led_status);
    // 添加Brightness字段, 亮度值为0-100
    cJSON* brightness = cJSON_AddObjectToObject(params, "Brightness");
    cJSON_AddNumberToObject(brightness, "value", led_brightness);

    // 往prams中添加RGBColor对象
    cJSON* rgb_color = cJSON_AddObjectToObject(params, "RGBColor");
    cJSON* color_value_js = cJSON_AddObjectToObject(rgb_color, "value");
    cJSON_AddNumberToObject(color_value_js, "Red", ws2812_red);
    cJSON_AddNumberToObject(color_value_js, "Green", ws2812_green);
    cJSON_AddNumberToObject(color_value_js, "Blue", ws2812_blue);
    
    return root;
}
