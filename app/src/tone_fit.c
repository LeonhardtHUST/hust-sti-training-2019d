#include "tone_fit.h"

#include <math.h>
#include <stddef.h>

#define TWO_PI 6.28318530718f
/* ADC1 顺序采样 CH1 → CH2，42.5 MHz 下每次转换为 6.5 + 12.5 个时钟。 */
#define CHANNEL_DELAY_S (19.0f / 42500000.0f)

bool tone_fit(const uint16_t *ch1, const uint16_t *ch2, uint32_t count,
              float freq_hz, float sample_hz, float *vpp1, float *vpp2,
              float *phase_deg)
{
  if (!ch1 || !ch2 || !vpp1 || !vpp2 || !phase_deg || count < 3u ||
      !isfinite(freq_hz) || !isfinite(sample_hz) ||
      freq_hz <= 0.0f || sample_hz <= 0.0f) {
    return false;
  }

  /* 保留离散频率符号，超过 Nyquist 时仍能恢复已知单音的超前/滞后。 */
  const float step = TWO_PI * (remainderf(freq_hz, sample_hz) / sample_hz);
  const float dc = cosf(step), ds = sinf(step);
  float c = 1.0f, s = 0.0f;
  float sum_c = 0.0f, sum_s = 0.0f, cc = 0.0f, ss = 0.0f, cs = 0.0f;
  float sum_x = 0.0f, xc = 0.0f, xs = 0.0f;
  float sum_y = 0.0f, yc = 0.0f, ys = 0.0f;
  uint32_t rails1 = 0u, rails2 = 0u;
  for (uint32_t i = 0; i < count; ++i) {
    rails1 += ch1[i] == 0u || ch1[i] >= 4095u;
    rails2 += ch2[i] == 0u || ch2[i] >= 4095u;
    /* 先移除粗略偏置，减小大直流、小信号时的累加误差。 */
    const float x = (float)ch1[i] - ch1[0];
    const float y = (float)ch2[i] - ch2[0];
    sum_c += c;
    sum_s += s;
    cc += c * c;
    ss += s * s;
    cs += c * s;
    sum_x += x;
    xc += x * c;
    xs += x * s;
    sum_y += y;
    yc += y * c;
    ys += y * s;
    const float next_c = c * dc - s * ds;
    s = s * dc + c * ds;
    c = next_c;
  }

  /* 长时间贴轨时，少数非零样本的投影会产生虚假的基波与电阻。 */
  if (rails1 >= count - count / 10u || rails2 >= count - count / 10u) {
    return false;
  }

  /* 消去直流项，两路共用同一组正规方程，允许窗口包含非整数周期。 */
  const float n = (float)count;
  const float mean_c = sum_c / n, mean_s = sum_s / n;
  cc -= sum_c * mean_c;
  ss -= sum_s * mean_s;
  cs -= sum_c * mean_s;
  xc -= sum_x * mean_c;
  xs -= sum_x * mean_s;
  yc -= sum_y * mean_c;
  ys -= sum_y * mean_s;
  const float det = cc * ss - cs * cs;
  /* 正交且整周期时 det = n²/4。接近直流或半采样率时可能退化。 */
  if (!(det > 0.001f * n * n)) {
    return false;
  }

  /* a cos(wt) + b sin(wt) 对应复幅值 a − jb。 */
  const float a1 = (xc * ss - xs * cs) / det;
  const float b1 = (xs * cc - xc * cs) / det;
  const float a2 = (yc * ss - ys * cs) / det;
  const float b2 = (ys * cc - yc * cs) / det;
  *vpp1 = 2.0f * sqrtf(a1 * a1 + b1 * b1);
  *vpp2 = 2.0f * sqrtf(a2 * a2 + b2 * b2);
  *phase_deg = 0.0f;
  if (*vpp1 > 0.0f && *vpp2 > 0.0f) {
    const float delta = atan2f(b1 * a2 - a1 * b2, a1 * a2 + b1 * b2);
    *phase_deg = remainderf(delta * (360.0f / TWO_PI) -
                            360.0f * freq_hz * CHANNEL_DELAY_S, 360.0f);
  }
  return true;
}
