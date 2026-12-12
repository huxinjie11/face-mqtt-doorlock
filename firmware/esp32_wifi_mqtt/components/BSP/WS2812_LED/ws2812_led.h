#ifndef __WS2812_LED_H__
#define __WS2812_LED_H__

#include <stdint.h>

void my_led_flash_init(void);
void my_led_flash_light(uint8_t r,uint8_t g,uint8_t b);
void my_led_set_pixel(uint8_t index, uint8_t r,uint8_t g,uint8_t b);
void my_led_refresh(void);
void my_led_flash_clear(void);

#endif // __WS2812_LED_H__
