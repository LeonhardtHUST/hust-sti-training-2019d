/**
 * @file    sweep_math.h
 * @brief   软件五的纯计算：对数扫频点、增益、截止频率、输入/输出电阻。
 *
 * @note    本模块不依赖 HAL，也不访问外设，可在主机上直接做 L2 回归。
 *          硬件切换（串联电阻、负载电阻）不在本模块内，接口只接收测量值。
 */

#ifndef SWEEP_MATH_H
#define SWEEP_MATH_H

#include <float.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 非法结果标记；合法增益不会达到该量级。 */
#define SWEEP_INVALID_RESULT (-FLT_MAX)

/** @brief 输出为 0 时的增益下限，避免 log10(0) 产生 -inf。 */
#define SWEEP_GAIN_FLOOR_DB  (-120.0f)

/** @brief 课件第 15 页规定的中频增益参考频率。 */
#define SWEEP_MID_HZ 1000u

/** @brief 一个频点的幅度/增益结果。 */
typedef struct {
    uint32_t freq_hz;
    float    gain_db;
} sweep_gain_point_t;

/**
 * @brief 计算对数扫频点数：K = floor(P × log10(f_max / f_min)) + 1。
 * @return 点数；参数非法返回 0；f_max > f_min 时至少返回 2
 */
uint32_t sweep_point_count(uint32_t f_min_hz, uint32_t f_max_hz,
                           uint32_t points_per_decade);

/**
 * @brief 计算第 index 个对数频点。
 * @return 频率；参数非法返回 0
 */
uint32_t sweep_frequency_at(uint32_t f_min_hz, uint32_t f_max_hz,
                            uint32_t count, uint32_t index);

/** 整数 Hz 严格递增，跨越 1 kHz 且有内点时保留中频实测点。 */
uint32_t sweep_next_hz(uint32_t first, uint32_t last, uint32_t count,
                       uint32_t index, uint32_t previous);


/**
 * @brief 计算增益：20 × log10(output_vpp / input_vpp)。
 * @return 增益 dB；输入非法返回 SWEEP_INVALID_RESULT；输出为 0 返回下限
 */
float sweep_gain_db(float input_vpp, float output_vpp);

/**
 * @brief 在升序频点间按 log10(f) 插值。范围外或数据无效时返回 SWEEP_INVALID_RESULT。
 */
float sweep_gain_at(const sweep_gain_point_t *points, uint32_t count, uint32_t freq_hz);

/**
 * @brief 提取 1 kHz 增益及其两侧最近的 -3 dB 截止频率。
 * @note  中频未覆盖时 mid_db 为 SWEEP_INVALID_RESULT。未找到交点的频率为 0。
 *        可传 NULL 忽略任一输出。
 */
void sweep_band_edges(const sweep_gain_point_t *points, uint32_t count,
                      float *mid_db, float *low_hz, float *high_hz);

/**
 * @brief 从 1 kHz 向高频查找首次下降至阈值的频点，按 log10(f) 插值。
 * @param[in] points      按频率升序排列的频点
 * @param[in] count       点数
 * @param[in] threshold_db 阈值，例如中频增益 - 3.0f
 * @return 截止频率；未找到返回 0；参数非法返回 SWEEP_INVALID_RESULT
 */
float sweep_cutoff_hz(const sweep_gain_point_t *points, uint32_t count,
                      float threshold_db);

/**
 * @brief 输入电阻：Rin = Rs × Vin / (Vsource - Vin)。
 * @param[in] source_vpp        信号源开路峰峰值
 * @param[in] input_vpp         串联电阻后被测输入端的峰峰值
 * @param[in] series_resistor_ohm 串联电阻
 * @return 输入电阻；参数非法返回 SWEEP_INVALID_RESULT
 */
float sweep_input_resistance_ohm(float source_vpp, float input_vpp,
                                 float series_resistor_ohm);

/**
 * @brief 输出电阻：Rout = RL × (Vopen - Vloaded) / Vloaded。
 * @param[in] open_vpp            输出端空载峰峰值
 * @param[in] loaded_vpp          接负载后的峰峰值
 * @param[in] load_resistor_ohm   负载电阻
 * @return 输出电阻；参数非法返回 SWEEP_INVALID_RESULT
 */
float sweep_output_resistance_ohm(float open_vpp, float loaded_vpp,
                                  float load_resistor_ohm);

#ifdef __cplusplus
}
#endif

#endif /* SWEEP_MATH_H */
