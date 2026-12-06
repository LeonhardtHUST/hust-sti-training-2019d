/**
 * @file    bode_fit.h
 * @brief   软件五：G474 上可运行的 Bode 幅频曲线拟合。
 *
 * @note    算法是固定邻域（默认 9 点）的局部二次回归，邻域在 log10(f) 域内
 *          按 tricube 权重加权，并做一次 bisquare 稳健重加权。复杂度
 *          O(count × span²)，count ≤ 128、span = 9 时只有约 10 k 次浮点乘加，
 *          不需要动态内存，适合 170 MHz 的 Cortex-M4F 在主循环里一次算完。
 *
 *          本模块不依赖 HAL，可以在主机上做 L2 回归；输入必须按频率升序，
 *          x 为 log10(freq_hz)，y 为增益 dB。
 */

#ifndef BODE_FIT_H
#define BODE_FIT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 拟合模块支持的最大点数；与 measurement 的结果数组一致。 */
#define BODE_FIT_MAX_POINTS 128u

/** @brief TFT 上默认使用的邻域点数（奇数，约 0.45 decade）。 */
#define BODE_FIT_DEFAULT_SPAN 9u

/**
 * @brief 对幅频曲线做局部二次稳健拟合。
 *
 * @param[in]  x             log10(freq_hz)，按升序排列
 * @param[in]  y             增益，单位 dB
 * @param[in]  count         点数，2..BODE_FIT_MAX_POINTS
 * @param[in]  span          邻域点数，自动限制到 [3, count] 并取奇数
 * @param[in]  robust_iters  稳健重加权次数，0..3；TFT 默认 1
 * @param[out] out           拟合值，与 y 同索引；调用者保证容量 ≥ count
 *
 * @return 实际使用的邻域点数；参数非法返回 0
 *
 * @note  count < 3 时直接复制 y 到 out，返回 count。模块内部使用静态
 *        临时数组，不可在中断或并发上下文中调用；本工程只在主循环调用。
 */
uint32_t bode_fit_smooth(const float *x, const float *y, uint32_t count,
                         uint32_t span, uint32_t robust_iters, float *out);

#ifdef __cplusplus
}
#endif

#endif /* BODE_FIT_H */
