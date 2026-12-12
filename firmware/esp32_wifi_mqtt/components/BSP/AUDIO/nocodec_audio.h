#ifndef _NOCODEC_AUDIO_H_
#define _NOCODEC_AUDIO_H_
#include "driver/gpio.h"

/* ==================== 板载 NS4168 功放 (无 codec 芯片, I2S 直驱) ====================
 * 依据 CX-ESP32S3 原理图:
 *   U5 = NS4168 (3W I2S 数字功放)
 *   pin1 CTRL  <- SPK_EN (挂在 XL9555 的 P0_0, 即 SPK_EN_IO, 高电平使能)
 *   pin2 LRCLK <- IO9
 *   pin3 BCLK  <- IO46
 *   pin4 SDATA <- IO8
 *   pin5 VON / pin8 VOP -> 喇叭 (经 C17 100uF 隔直)
 * 注意: 必须先把 XL9555 的 SPK_EN 置 1, 否则 I2S 数据再对也没有声音 */
#define I2S_BCLK    GPIO_NUM_46     /* I2S 位时钟 */
#define I2S_WS      GPIO_NUM_9      /* I2S 声道选择线 (LRCLK) */
#define I2S_SDOUT   GPIO_NUM_8      /* I2S 数据线 (SDATA) */

/**
 * @brief 初始化喇叭 (I2S_NUM_1, 16bit 单声道, 主模式)
 * @param bclk 时钟GPIO
 * @param ws 声道线GPIO
 * @param dout 数据GPIO
 * @param sample_rate 采样率 (本板按 16000 使用)
 * @return 无
 */
void init_speaker(gpio_num_t bclk, gpio_num_t ws, gpio_num_t dout, uint32_t sample_rate);

/**
 * @brief 音频输出 (阻塞写, 超时 200ms)
 * @param data 16位 PCM 数据
 * @param samples 写入的数据长度, 单位(字)
 * @return 实际写入的数据长度, 单位(字)
 */
int audio_write(const int16_t *data, int samples);

#endif
