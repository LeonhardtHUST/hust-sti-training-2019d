/**
 * @file    key.h
 * @brief   按键扫描与事件上报。
 *
 * @note    KEY1 = PB8（BOOT0），板上 10 kΩ 下拉、按下为高电平；
 *          去抖在 key.c 里做（10 ms 采样、连续 3 次一致才翻转）。
 *          短按在松开时上报 KEY_EVENT_ACQUIRE；按住超过
 *          KEY_LONG_PRESS_MS 时上报 KEY_EVENT_SWEEP，松开不再重复上报。
 *          连点（双击）由调用方用 KEY_DOUBLE_CLICK_MS 判定，key 模块本身
 *          只上报单次短按事件。本模块只产出事件，不直接调用业务模块。
 */

#ifndef KEY_H
#define KEY_H

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 长按判定时间（ms）：按住达到该时间上报一次扫频事件。 */
#define KEY_LONG_PRESS_MS 1000u

/** @brief 双击判定窗口（ms）：两次短按松开间隔不超过该值视为连点。 */
#define KEY_DOUBLE_CLICK_MS 450u

/** @brief 按键事件。 */
typedef enum {
    KEY_EVENT_NONE = 0,
    KEY_EVENT_ACQUIRE, /*!< 软件四：短按触发一次采集 */
    KEY_EVENT_SWEEP    /*!< 软件五：长按启动一次扫频测量 */
} key_event_t;

/**
 * @brief 按键模块初始化。
 * @note  记录上电电平并复位去抖计数；引脚与上下拉由 .ioc 配置
 *        （PB8 / BOOT0，板载 10 kΩ 下拉）。
 */
void key_init(void);

/**
 * @brief 主循环轮询，返回本次扫描产生的事件。
 * @retval KEY_EVENT_NONE 无事件
 * @note  10 ms 采样、连续 3 次一致才翻转状态，一次按下只上报一次。
 */
key_event_t key_poll(void);

#ifdef __cplusplus
}
#endif

#endif /* KEY_H */
