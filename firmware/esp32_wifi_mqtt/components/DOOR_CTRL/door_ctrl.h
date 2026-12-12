#ifndef __DOOR_CTRL_H__
#define __DOOR_CTRL_H__

#include <stdbool.h>
#include <stdint.h>

/* ==================== 门锁执行层 ====================
 * 职责: 把"开锁"这个业务动作翻译成硬件动作
 *   当前: 蓝灯(GPIO15)点亮 + 喇叭播报"开锁成功"
 *   之后: 再加 SG90 舵机 (只需补 door_lock_motion() 一处)
 * 注意: door_unlock() 只投递事件, 不阻塞, 可以从 MQTT 回调里安全调用 */

/**
 * @brief 初始化执行层: 蓝灯 PWM -> XL9555(功放使能) -> I2S 喇叭 -> 事件任务
 * @note  必须在 onenet_dm_init() 之后调用 (两者都用 GPIO15 的 LEDC, 后配的生效)
 */
void door_ctrl_init(void);

/**
 * @brief 触发一次开锁动作 (异步, 立即返回)
 */
void door_unlock(void);

/**
 * @brief 只播报语音, 不开锁 (调试用)
 */
void door_voice_say_unlock(void);

/**
 * @brief 蓝灯常亮/熄灭 (调试用)
 */
void door_led_set(bool on);

/**
 * @brief 语音播放队列是否空闲 (开锁流程是否执行完)
 */
bool door_ctrl_is_idle(void);

#endif
