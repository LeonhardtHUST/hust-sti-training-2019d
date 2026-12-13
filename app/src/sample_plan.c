#include "sample_plan.h"
#include "acquisition.h"

uint32_t sample_period_ticks(uint32_t frequency_hz)
{
  if (frequency_hz < 2u || frequency_hz > 1000000u) {
    return 0u;
  }

  /* 低频一帧至少两周期。ADC1 每次触发需 2 × 19 个 42.5 MHz 周期。 */
  const uint32_t rate = frequency_hz * ACQ_SAMPLES_PER_PERIOD;
  uint32_t ticks = (SAMPLE_TIMER_HZ + rate - 1u) / rate;
  if (ticks < SAMPLE_MIN_TICKS) {
    ticks = SAMPLE_MIN_TICKS;
  }

  /* 已知单音欠采样时，避开每半周期的整数倍，防止正交分量退化。
   * 800 点至少离直流和 Nyquist 各 8 个频率格。 */
  if (frequency_hz >= 450000u) {
    for (; ticks <= 48u; ++ticks) {
      const uint32_t residue = (2u * frequency_hz * ticks) % SAMPLE_TIMER_HZ;
      if (residue >= SAMPLE_TIMER_HZ / 50u &&
          residue <= SAMPLE_TIMER_HZ - SAMPLE_TIMER_HZ / 50u) {
        return ticks;
      }
    }
    return 0u;
  }
  return ticks;
}
