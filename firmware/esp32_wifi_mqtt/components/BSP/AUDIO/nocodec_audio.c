#include "nocodec_audio.h"
#include "driver/i2s_std.h"
#include "esp_err.h"
#include "esp_log.h"

static const char *TAG = "audio";

static i2s_chan_handle_t tx_handle = NULL;

/* 初始化 NS4168 I2S 喇叭：I2S_NUM_1 主模式、16bit 单声道、按传入采样率配置。 */
void init_speaker(gpio_num_t bclk, gpio_num_t ws, gpio_num_t dout, uint32_t sample_rate)
{
    if (tx_handle != NULL) {
        ESP_LOGW(TAG, "speaker already initialized");
        return;
    }

    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_MASTER);
    chan_cfg.auto_clear_after_cb = true;
    ESP_ERROR_CHECK(i2s_new_channel(&chan_cfg, &tx_handle, NULL));

    i2s_std_config_t std_cfg = {
        .clk_cfg  = I2S_STD_CLK_DEFAULT_CONFIG(sample_rate),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = bclk,
            .ws   = ws,
            .dout = dout,
            .din  = I2S_GPIO_UNUSED,
        },
    };
    /* 单声道模式会在两个 slot 中发送同样的数据, 这里选右声道与 xiaozhi 工程保持一致 */
    std_cfg.slot_cfg.slot_mask = I2S_STD_SLOT_RIGHT;

    ESP_ERROR_CHECK(i2s_channel_init_std_mode(tx_handle, &std_cfg));
    ESP_ERROR_CHECK(i2s_channel_enable(tx_handle));

    ESP_LOGI(TAG, "speaker ready: bclk=%d ws=%d dout=%d @%luHz", bclk, ws, dout, (unsigned long)sample_rate);
}

/* 写 PCM 到 I2S：返回实际写入的采样数，会阻塞到 DMA 有空位。 */
int audio_write(const int16_t *data, int samples)
{
    if (tx_handle == NULL || data == NULL || samples <= 0) {
        return 0;
    }
    size_t bytes_write = 0;
    i2s_channel_write(tx_handle, data, (size_t)samples * 2, &bytes_write, 200);
    return (int)(bytes_write / 2);
}
