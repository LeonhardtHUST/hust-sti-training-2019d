/**
 * @file    key.c
 * @brief   KEY1（PB8 / BOOT0）扫描、去抖与短按/长按事件。
 *
 * 采样周期 10 ms，连续 3 次采样一致才认账（判决窗口 30 ms）。
 * 短按：松开时上报 KEY_EVENT_ACQUIRE；
 * 长按：按住达到 KEY_LONG_PRESS_MS 时上报 KEY_EVENT_SWEEP，松开不再上报。
 * 全程非阻塞：没有 HAL_Delay，靠 HAL_GetTick() 控制节拍。
 */

#include <stdbool.h>
#include <stdint.h>

#include "key.h"
#include "xpulse.h"     /* 板级引脚映射 + stm32g4xx_hal.h */

#define KEY_SCAN_MS    10u   /* 采样周期 */
#define KEY_STABLE_N    3u   /* 连续一致次数 */

_Static_assert(KEY_DOUBLE_CLICK_MS < KEY_LONG_PRESS_MS,
               "双击窗口必须短于长按时间，否则短按会被长按吞掉");
_Static_assert(KEY_DOUBLE_CLICK_MIN_MS < KEY_DOUBLE_CLICK_MAX_MS,
               "双击窗口下限必须小于上限");
_Static_assert(KEY_DOUBLE_CLICK_MAX_MS < KEY_LONG_PRESS_MS,
               "双击窗口上限必须短于长按时间");

static uint32_t s_double_click_ms = KEY_DOUBLE_CLICK_MS;
static uint8_t  key_status_prev;        /*!< 上一次采样值 */
static uint8_t  consistency_counter;    /*!< 连续一致计数 */
static uint8_t  stable_state;           /*!< 去抖后的稳定状态：1 = 按下 */
static uint32_t last_sample_time;       /*!< 上次采样时刻 */
static uint32_t press_start_time;       /*!< 本次按下的起始时刻 */
static bool     long_reported;          /*!< 本次按住是否已上报过长按 */

/** @brief 读原始电平（板上有 10 kΩ 下拉，按下为高）。 */
static uint8_t key_read_raw(void)
{
    return (HAL_GPIO_ReadPin(XPULSE_KEY_BOOT_GPIO_Port, XPULSE_KEY_BOOT_Pin)
            == XPULSE_KEY_BOOT_ACTIVE) ? 1u : 0u;
}

/** @brief 初始化按键扫描状态。 */
void key_init(void)
{
    const uint32_t now = HAL_GetTick();

    key_status_prev = key_read_raw();
    consistency_counter = 0u;
    stable_state = key_status_prev;
    last_sample_time = now;
    press_start_time = now;
    long_reported = false;
}

void key_set_double_click_ms(uint32_t ms)
{
    if (ms < KEY_DOUBLE_CLICK_MIN_MS) {
        ms = KEY_DOUBLE_CLICK_MIN_MS;
    } else if (ms > KEY_DOUBLE_CLICK_MAX_MS) {
        ms = KEY_DOUBLE_CLICK_MAX_MS;
    }
    s_double_click_ms = ms;
}

uint32_t key_double_click_ms(void)
{
    return s_double_click_ms;
}

/** @brief 轮询按键状态。
 *
 * @return 按键事件，如果没有事件则返回 KEY_EVENT_NONE。
 */
key_event_t key_poll(void)
{
    const uint32_t now = HAL_GetTick();
    key_event_t event = KEY_EVENT_NONE;

    if ((now - last_sample_time) < KEY_SCAN_MS) {
        return KEY_EVENT_NONE;
    }
    last_sample_time = now;

    const uint8_t raw = key_read_raw();

    if (raw != key_status_prev) {
        /* 采样跳变：仍在抖动，重新计数。 */
        key_status_prev = raw;
        consistency_counter = 0u;
        return KEY_EVENT_NONE;
    }

    if (consistency_counter < KEY_STABLE_N) {
        consistency_counter++;
    }

    if ((consistency_counter == KEY_STABLE_N) && (raw != stable_state)) {
        stable_state = raw;
        if (raw != 0u) {
            press_start_time = now;
            long_reported = false;
        } else if (!long_reported) {
            event = KEY_EVENT_ACQUIRE;
        }
    }

    if ((stable_state != 0u) && !long_reported &&
        ((now - press_start_time) >= KEY_LONG_PRESS_MS)) {
        long_reported = true;
        event = KEY_EVENT_SWEEP;
    }

    return event;
}
