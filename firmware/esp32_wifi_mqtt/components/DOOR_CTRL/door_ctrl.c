#include "door_ctrl.h"
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "driver/ledc.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "nocodec_audio.h"
#include "xl9555.h"

static const char *TAG = "DOOR";

/* ==================== 参数 ==================== */
#define AUDIO_SAMPLE_RATE       16000       /* 与 NS4168 链路/小智工程一致 */
#define VOICE_CHUNK_SAMPLES     960         /* 60ms 一块, 避免单次写太大阻塞 */

#define LED_GPIO_PIN            GPIO_NUM_15 /* 板载蓝色 LED2 (NPN 驱动, 高电平点亮) */
#define LED_LEDC_SPEED          LEDC_LOW_SPEED_MODE
#define LED_LEDC_CHANNEL        LEDC_CHANNEL_1   /* ch0 被 onenet_dm 占用, 这里用 ch1 */
#define LED_LEDC_TIMER          LEDC_TIMER_1
#define LED_DUTY_ON             2048         /* 12bit -> 50% 亮度 */
#define LED_DUTY_OFF            0

/* ---- 舵机 SG92R (50Hz PWM, 0.5~2.5ms -> 0~180 度) ----
 * 引脚 IO16: 板载红外发射脚(经 R35 1K -> Q8 -> IR333), 本项目不用红外,
 *           从 JP2 第 2 脚引出即可给舵机当信号线。
 *           副作用: 红外 LED 跟着 50Hz 微闪, 不可见、无影响。
 * 定时器/通道避开: onenet_dm = TIMER_0/CH0, 蓝灯 = TIMER_1/CH1
 */
#define SERVO_GPIO_PIN          GPIO_NUM_16
#define SERVO_LEDC_SPEED        LEDC_LOW_SPEED_MODE
#define SERVO_LEDC_CHANNEL      LEDC_CHANNEL_2
#define SERVO_LEDC_TIMER        LEDC_TIMER_2
#define SERVO_FREQ_HZ           50
#define SERVO_RES_BITS          LEDC_TIMER_14_BIT   /* 16384 格 / 20ms, 1 格≈1.22us */
#define SERVO_PERIOD_US         20000
#define SERVO_PULSE_MIN_US      500          /* 0 度; 若到 0 度嗡嗡响, 调到 550~600 */
#define SERVO_PULSE_MAX_US      2500         /* 180 度 */
#define SERVO_ANGLE_OPEN        90           /* 90 度 = 开锁(锁舌打开) */
#define SERVO_ANGLE_LOCK        0            /* 0 度 = 关锁(锁舌复位) */

/* 由 CMake EMBED_FILES 生成的符号 (unlock_voice.pcm: 16kHz/16bit/mono 裸 PCM) */
extern const uint8_t unlock_voice_pcm_start[] asm("_binary_unlock_voice_pcm_start");
extern const uint8_t unlock_voice_pcm_end[]   asm("_binary_unlock_voice_pcm_end");

typedef enum {
    DOOR_EV_UNLOCK = 0,
    DOOR_EV_SAY    = 1,
} door_ev_t;

static QueueHandle_t s_queue = NULL;
static volatile bool s_busy = false;

/* ==================== 蓝灯 ==================== */
/* 初始化蓝灯 LED2：GPIO15 + LEDC 5kHz/12bit，50% 占空比即最亮。 */
static void led_init(void)
{
    ledc_timer_config_t timer_cfg = {
        .speed_mode      = LED_LEDC_SPEED,
        .timer_num       = LED_LEDC_TIMER,
        .duty_resolution = LEDC_TIMER_12_BIT,
        .freq_hz         = 5000,
        .clk_cfg         = LEDC_AUTO_CLK,
    };
    ESP_ERROR_CHECK(ledc_timer_config(&timer_cfg));

    ledc_channel_config_t ch_cfg = {
        .gpio_num   = LED_GPIO_PIN,
        .speed_mode = LED_LEDC_SPEED,
        .channel    = LED_LEDC_CHANNEL,
        .timer_sel  = LED_LEDC_TIMER,
        .duty       = LED_DUTY_OFF,
        .hpoint     = 0,
    };
    ESP_ERROR_CHECK(ledc_channel_config(&ch_cfg));
    ESP_LOGI(TAG, "蓝灯就绪 (GPIO%d, LEDC ch%d)", LED_GPIO_PIN, LED_LEDC_CHANNEL);
}

/* 开/关蓝灯：on=true 输出 50% 占空比，false 关断。 */
void door_led_set(bool on)
{
    ledc_set_duty(LED_LEDC_SPEED, LED_LEDC_CHANNEL, on ? LED_DUTY_ON : LED_DUTY_OFF);
    ledc_update_duty(LED_LEDC_SPEED, LED_LEDC_CHANNEL);
}

/* ==================== 语音 ==================== */
/* 播放裸 PCM（16kHz/16bit/单声道）：按 60ms 分块写 I2S，末尾补静音收尾。 */
static void voice_play(const uint8_t *pcm, size_t bytes)
{
    const int16_t *p = (const int16_t *)pcm;
    size_t samples = bytes / 2;
    size_t done = 0;

    while (done < samples) {
        size_t chunk = samples - done;
        if (chunk > VOICE_CHUNK_SAMPLES) {
            chunk = VOICE_CHUNK_SAMPLES;
        }
        audio_write(&p[done], (int)chunk);
        done += chunk;
        /* 让出 CPU, 避免长时间占用导致 IDLE 任务饿死/看门狗 */
        vTaskDelay(1);
    }
    /* 末尾补一小段静音, 让功放把残响吐干净 */
    static const int16_t silence[64] = {0};
    audio_write(silence, 64);
}

/* 播报“开锁成功”：把编译进固件的 unlock_voice.pcm 交给 voice_play。 */
void door_voice_say_unlock(void)
{
    ESP_LOGI(TAG, "[语音] 开始播报");
    voice_play(unlock_voice_pcm_start,
               (size_t)(unlock_voice_pcm_end - unlock_voice_pcm_start));
    ESP_LOGI(TAG, "[语音] 播报结束");
}

/* ==================== 舵机 ==================== */
/* 舵机角度设定：0~180 度 -> 0.5~2.5ms 脉宽 -> 14bit LEDC 占空比。 */
static void servo_set_angle(int deg)
{
    if (deg < 0)   deg = 0;
    if (deg > 180) deg = 180;

    /* 脉宽(us) -> LEDC 占空比计数: 14bit 满量程 16384 对应 20ms */
    uint32_t pulse_us = SERVO_PULSE_MIN_US +
                        (uint32_t)((SERVO_PULSE_MAX_US - SERVO_PULSE_MIN_US) * deg) / 180;
    uint32_t duty = (uint32_t)(((uint64_t)pulse_us * (1u << SERVO_RES_BITS)) / SERVO_PERIOD_US);

    ledc_set_duty(SERVO_LEDC_SPEED, SERVO_LEDC_CHANNEL, duty);
    ledc_update_duty(SERVO_LEDC_SPEED, SERVO_LEDC_CHANNEL);
}

/* 初始化舵机 PWM：50Hz/14bit，独立 TIMER_2/CHANNEL_2，上电先回关锁位。 */
static void servo_init(void)
{
    ledc_timer_config_t timer_cfg = {
        .speed_mode      = SERVO_LEDC_SPEED,
        .timer_num       = SERVO_LEDC_TIMER,
        .duty_resolution = SERVO_RES_BITS,
        .freq_hz         = SERVO_FREQ_HZ,
        .clk_cfg         = LEDC_AUTO_CLK,
    };
    ESP_ERROR_CHECK(ledc_timer_config(&timer_cfg));

    ledc_channel_config_t ch_cfg = {
        .gpio_num   = SERVO_GPIO_PIN,
        .speed_mode = SERVO_LEDC_SPEED,
        .channel    = SERVO_LEDC_CHANNEL,
        .timer_sel  = SERVO_LEDC_TIMER,
        .duty       = 0,
        .hpoint     = 0,
    };
    ESP_ERROR_CHECK(ledc_channel_config(&ch_cfg));

    servo_set_angle(SERVO_ANGLE_LOCK);       /* 上电先回关锁位, 避免舵机乱停在半路 */
    ESP_LOGI(TAG, "舵机就绪 (GPIO%d, %dHz, %d~%dus, 上电回 %d 度)",
             SERVO_GPIO_PIN, SERVO_FREQ_HZ, SERVO_PULSE_MIN_US,
             SERVO_PULSE_MAX_US, SERVO_ANGLE_LOCK);
}

/* ==================== 开锁动作 ==================== */
/* 开锁动作：舵机转到 90 度，等 250ms 让它走到位。 */
static void door_lock_motion(void)
{
    ESP_LOGI(TAG, "[动作] 舵机转到 %d 度 (开锁)", SERVO_ANGLE_OPEN);
    servo_set_angle(SERVO_ANGLE_OPEN);
    vTaskDelay(pdMS_TO_TICKS(250));          /* SG92R 转 90 度约 150ms, 等它到位再播报 */
}

/* 播报结束后再关锁, 否则锁舌会在播报中途弹回去, 看着像没开 */
/* 关锁动作：舵机回 0 度（播报结束后调用，避免锁舌中途弹回）。 */
static void door_lock_home(void)
{
    ESP_LOGI(TAG, "[动作] 舵机回 %d 度 (关锁)", SERVO_ANGLE_LOCK);
    servo_set_angle(SERVO_ANGLE_LOCK);
    vTaskDelay(pdMS_TO_TICKS(150));
}

/* 门锁任务主循环：从队列取事件，串行执行“灯 -> 舵机 -> 语音 -> 回位 -> 灯灭”。 */
static void door_task(void *arg)
{
    door_ev_t ev;
    for (;;) {
        if (xQueueReceive(s_queue, &ev, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        s_busy = true;

        if (ev == DOOR_EV_UNLOCK) {
            ESP_LOGI(TAG, "======== 开锁流程开始 ========");
            door_led_set(true);              /* 1. 灯亮 */
            door_lock_motion();              /* 2. 舵机转 90 度 -> 锁舌打开 */
            door_voice_say_unlock();         /* 3. 语音播报(舵机保持 90 度) */
            door_lock_home();                /* 4. 播报完舵机回 0 度 -> 关锁 */
            door_led_set(false);             /* 5. 灯灭 */
            ESP_LOGI(TAG, "======== 开锁流程结束 ========");
        } else if (ev == DOOR_EV_SAY) {
            door_voice_say_unlock();
        }

        s_busy = false;
    }
}

/* 外部唯一开锁入口（MQTT 回调、开机自检都调它）：只入队，绝不阻塞调用者。 */
void door_unlock(void)
{
    door_ev_t ev = DOOR_EV_UNLOCK;
    if (s_queue == NULL) {
        ESP_LOGW(TAG, "door_ctrl 未初始化");
        return;
    }
    /* 队列长度 1: 正在开锁时重复命令直接丢弃, 天然防抖 */
    if (xQueueSend(s_queue, &ev, 0) != pdTRUE) {
        ESP_LOGW(TAG, "开锁命令被丢弃(上一次还在执行)");
    } else {
        ESP_LOGI(TAG, "[命令] 收到开锁请求, 已入队");
    }
}

/* 查询是否空闲：没在忙且队列为空，可用于防重入判断。 */
bool door_ctrl_is_idle(void)
{
    return !s_busy && (s_queue != NULL) && (uxQueueMessagesWaiting(s_queue) == 0);
}

/* 初始化整条执行链：蓝灯 -> 舵机 -> XL9555 功放使能 -> I2S 喇叭 -> 队列与任务。 */
void door_ctrl_init(void)
{
    /* 1. 蓝灯 */
    led_init();

    /* 1.5 舵机 (独立 LEDC 定时器/通道, 不影响蓝灯和 onenet_dm) */
    servo_init();

    /* 2. 功放使能 (SPK_EN 挂在 XL9555 的 P0_0) —— 这一步不做就完全没声音 */
    ESP_ERROR_CHECK(xl9555_init());
    xl9555_pin_write(SPK_EN_IO, 1);
    ESP_LOGI(TAG, "功放使能 SPK_EN=1, 等待上电稳定");
    vTaskDelay(pdMS_TO_TICKS(120));

    /* 3. I2S 喇叭 */
    init_speaker(I2S_BCLK, I2S_WS, I2S_SDOUT, AUDIO_SAMPLE_RATE);

    /* 4. 事件队列 + 任务 (播报放独立任务, 绝不占用 MQTT 回调) */
    s_queue = xQueueCreate(1, sizeof(door_ev_t));
    if (s_queue == NULL) {
        ESP_LOGE(TAG, "创建队列失败");
        return;
    }
    xTaskCreate(door_task, "door_task", 4096, NULL, 6, NULL);

    ESP_LOGI(TAG, "语音素材: %d 字节, 约 %.2f 秒",
             (int)(unlock_voice_pcm_end - unlock_voice_pcm_start),
             (double)(unlock_voice_pcm_end - unlock_voice_pcm_start) / 2.0 / AUDIO_SAMPLE_RATE);
}
