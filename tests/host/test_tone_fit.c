#include "tone_fit.h"
#include "sample_plan.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>

#define N 800u
static uint16_t x[N], y[N];

static void check_tone(float freq, float rate, float phase)
{
  const double tau = 6.283185307179586;
  for (unsigned i = 0; i < N; ++i) {
    double t = i / (double)rate;
    x[i] = (uint16_t)lround(3000 + 41 * sin(tau * freq * t + 1.3));
    y[i] = (uint16_t)lround(1200 + 920 * sin(tau * freq * (t + 19.0 / 42500000) +
                                              1.3 + tau * phase / 360));
  }
  float vx, vy, p;
  assert(tone_fit(x, y, N, freq, rate, &vx, &vy, &p));
  assert(fabsf(vx - 82) < 1.0f);
  assert(fabsf(vy - 1840) < 1.0f);
  assert(fabsf(remainderf(p - phase, 360.0f)) < 0.5f);
}

int main(void)
{
  float vx, vy, p;
  assert(!tone_fit(NULL, y, N, 1000, 400000, &vx, &vy, &p));
  assert(!tone_fit(x, y, N, NAN, 400000, &vx, &vy, &p));
  assert(!tone_fit(x, y, N, 10, 0, &vx, &vy, &p));
  assert(!tone_fit(x, y, N, 400000, 400000, &vx, &vy, &p));
  assert(!tone_fit(x, y, N, 200000, 400000, &vx, &vy, &p));
  /* 模拟上电瞬态后长期贴零，不能把尖峰的投影当成正弦。 */
  for (unsigned i = 0; i < N; ++i) {
    x[i] = i < 7 ? (uint16_t)(700 - 100 * i) : 0;
    y[i] = 2048;
  }
  assert(!tone_fit(x, y, N, 1000, 400000, &vx, &vy, &p));
  for (unsigned i = 0; i < N; ++i) x[i] = 4095;
  assert(!tone_fit(y, x, N, 1000, 400000, &vx, &vy, &p));
  for (unsigned i = 0; i < N; ++i) x[i] = 2048;
  assert(tone_fit(x, y, N, 1000, 400000, &vx, &vy, &p));
  assert(vx == 0 && vy == 0 && p == 0);
  assert(sample_period_ticks(2) == 42500);
  assert(sample_period_ticks(1000) == 85);
  assert(sample_period_ticks(100000) == 34);
  for (uint32_t f = 2; f <= 1000000; ++f) {
    const uint32_t t = sample_period_ticks(f);
    assert(t >= 34 && t <= 42500);
    assert((2u * f * t) % SAMPLE_TIMER_HZ != 0);
  }
  check_tone(17.0f * 500000000.0f / 4294967296.0f, 800, -20);
  check_tone(500000, (float)SAMPLE_TIMER_HZ / sample_period_ticks(500000), 85);
  check_tone(1000000, (float)SAMPLE_TIMER_HZ / sample_period_ticks(1000000), -75);
  check_tone(10, 4000, -90);
  check_tone(1000, 400000, 30);
  check_tone(1234, 400000, -110);
  check_tone(100000, 850000, 179);
  check_tone(650000, 1000000, -150);
  check_tone(1000000, 850000, 75);
  puts("all tone_fit tests passed");
}
