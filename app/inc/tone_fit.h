#ifndef TONE_FIT_H
#define TONE_FIT_H

#include <stdbool.h>
#include <stdint.h>

/**
 * 双路 ADC 码拟合直流 + 已知频率的单个正弦。sample_hz 为每通道实际采样率。
 * 输出基波峰峰值（ADC 码）和补偿顺序采样时间差后的 CH2−CH1 相位（±180°）。
 * 任一幅值为零时相位置零，无物理意义。参数错误、任一路至少 90% 贴轨或采样相位不足时返回 false。
 * 欠采样要求激励频率已知，其他频率成分不能混叠到该基波。
 */
bool tone_fit(const uint16_t *ch1, const uint16_t *ch2, uint32_t count,
              float freq_hz, float sample_hz, float *vpp1, float *vpp2,
              float *phase_deg);

#endif
