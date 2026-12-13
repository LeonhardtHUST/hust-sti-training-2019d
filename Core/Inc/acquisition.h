/**
 * @file    acquisition.h
 * @brief   软件四：TIM 触发 / ADC 双通道规则组 / DMA 的采集接口。
 *
 * @note    采集链路已实现：TIM6 以 400 kHz 触发 ADC1 规则组 CH1 -> CH2，
 *          DMA1_Channel1 搬运 1600 个半字。缓冲区由本模块独占持有。
 */

#ifndef ACQUISITION_H
#define ACQUISITION_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- 采样参数（推导过程见 docs/software4.md 第 2 节） ---- */
#define ACQ_SIGNAL_FREQ_HZ       1000u                                            /* 1 kHz */
#define ACQ_SAMPLES_PER_PERIOD   400u                                             /* 400 点/周期 */
#define ACQ_PERIODS              2u                                               /* 2 个周期 */
#define ACQ_CHANNEL_COUNT        2u                                               /* CH1 / CH2 */
#define ACQ_SAMPLES_PER_CHANNEL  (ACQ_SAMPLES_PER_PERIOD * ACQ_PERIODS)            /* 800 */
#define ACQ_TOTAL_SAMPLES        (ACQ_SAMPLES_PER_CHANNEL * ACQ_CHANNEL_COUNT)     /* 1600 */
#define ACQ_TRIGGER_RATE_HZ      (ACQ_SIGNAL_FREQ_HZ * ACQ_SAMPLES_PER_PERIOD)     /* 400 kHz */

/** @brief 采集接口返回码。 */
typedef enum {
    ACQ_OK = 0,
    ACQ_BUSY,
    ACQ_ERROR
} acq_status_t;

/**
 * @brief 一帧采样数据的只读视图。
 *
 * 缓冲区由 acquisition 模块独占持有，调用方不得写入；
 * 视图在下一帧采集启动前有效。
 */
typedef struct {
    const uint16_t *ch1; /*!< CH1 采样码值，长度 ACQ_SAMPLES_PER_CHANNEL */
    const uint16_t *ch2; /*!< CH2 采样码值，长度 ACQ_SAMPLES_PER_CHANNEL */
    uint32_t        count; /*!< 每个通道的有效点数 */
} acq_frame_t;

/* ---- 接口 ---- */

/**
 * @brief 采集模块初始化。
 * @note  ADC 校准失败时把状态置为 ACQ_ERROR，不阻塞主循环；后续 acq_start()
 *        返回 ACQ_ERROR，可调用 acq_reset() 重试。
 */
void acq_init(void);

/**
 * @brief 请求一次完整采集（通常由按键触发）。
 * @retval ACQ_OK    请求已被接受
 * @retval ACQ_BUSY  上一帧尚未取走
 * @retval ACQ_ERROR 采集链路处于错误状态
 */
acq_status_t acq_start(void);

/** TIM6 计数周期可变的单音测量。下一次 acq_start 恢复 400 kHz。 */
acq_status_t acq_start_period(uint32_t ticks);

/**
 * @brief 查询当前帧是否采集完成。
 */
bool acq_is_done(void);

/**
 * @brief 停止当前 DMA 并回到空闲状态，用于错误恢复或中止扫频。
 * @note  已完成但尚未取走的帧会被丢弃；下一次 acq_start() 可以重新开始。
 */
void acq_reset(void);

/**
 * @brief 取回已完成帧的只读视图。
 * @param[out] frame 输出视图，由本函数填充
 * @retval ACQ_OK    成功
 * @retval ACQ_BUSY  尚未采集完成
 * @retval ACQ_ERROR 参数错误
 */
acq_status_t acq_get_frame(acq_frame_t *frame);

#ifdef __cplusplus
}
#endif

#endif /* ACQUISITION_H */
