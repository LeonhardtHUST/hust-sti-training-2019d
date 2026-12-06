/**
 * @file    test_bode_fit.c
 * @brief   bode_fit.c 的主机回归（L2）。
 *
 * 用一阶低通 + 确定性“毛刺”检查：
 *   - 拟合曲线比原始数据更接近理想响应；
 *   - 平坦响应不被拟合算法拉弯；
 *   - 点数不足和非法参数有确定行为。
 */

#include <math.h>
#include <stdint.h>
#include <stdio.h>

#include "bode_fit.h"

#define TEST_COUNT 61u

static int s_failures;

static void expect_true(const char *label, int condition, float value)
{
    if (condition) {
        printf("ok   %-34s value=%.6f\n", label, value);
    } else {
        printf("FAIL %-34s value=%.6f\n", label, value);
        s_failures++;
    }
}

static float low_pass_gain(float freq_hz, float cutoff_hz)
{
    const float ratio = freq_hz / cutoff_hz;
    return -10.0f * log10f(1.0f + ratio * ratio);
}

static void fill_low_pass(float *x, float *y)
{
    for (uint32_t index = 0u; index < TEST_COUNT; index++) {
        const float ratio = (float)index / (float)(TEST_COUNT - 1u);
        const float freq = 100.0f * powf(1000.0f, ratio);
        x[index] = log10f(freq);
        const float noise =
            2.2f * sinf((float)index * 1.7f) + 0.9f * cosf((float)index * 3.1f);
        y[index] = low_pass_gain(freq, 10000.0f) + noise;
    }
}

static float rms_error(const float *actual, const float *reference)
{
    float sum = 0.0f;
    for (uint32_t index = 0u; index < TEST_COUNT; index++) {
        const float error = actual[index] - reference[index];
        sum += error * error;
    }
    return sqrtf(sum / (float)TEST_COUNT);
}

static void test_low_pass_smoothing(void)
{
    float x[TEST_COUNT];
    float y[TEST_COUNT];
    float ideal[TEST_COUNT];
    float fit[TEST_COUNT];

    fill_low_pass(x, y);
    for (uint32_t index = 0u; index < TEST_COUNT; index++) {
        const float freq = powf(10.0f, x[index]);
        ideal[index] = low_pass_gain(freq, 10000.0f);
    }

    const uint32_t span =
        bode_fit_smooth(x, y, TEST_COUNT, BODE_FIT_DEFAULT_SPAN, 1u, fit);
    expect_true("span returned", span == BODE_FIT_DEFAULT_SPAN, (float)span);

    const float raw_error = rms_error(y, ideal);
    const float fit_error = rms_error(fit, ideal);
    printf("     raw RMS = %.4f dB, fit RMS = %.4f dB\n", raw_error, fit_error);
    expect_true("fit beats raw by 2x", fit_error < raw_error * 0.5f,
                fit_error / raw_error);

    /* 拟合值不应出现 NaN/Inf；首尾也不能被邻域算法拉飞。 */
    int finite = 1;
    for (uint32_t index = 0u; index < TEST_COUNT; index++) {
        if (!isfinite(fit[index])) {
            finite = 0;
        }
    }
    expect_true("all fitted values finite", finite, 0.0f);
}

static void test_flat_response(void)
{
    float x[TEST_COUNT];
    float y[TEST_COUNT];
    float fit[TEST_COUNT];

    for (uint32_t index = 0u; index < TEST_COUNT; index++) {
        x[index] = 2.0f + (3.0f * (float)index) / (float)(TEST_COUNT - 1u);
        y[index] = 7.25f;
    }

    (void)bode_fit_smooth(x, y, TEST_COUNT, BODE_FIT_DEFAULT_SPAN, 2u, fit);

    float max_error = 0.0f;
    for (uint32_t index = 0u; index < TEST_COUNT; index++) {
        const float error = fabsf(fit[index] - 7.25f);
        if (error > max_error) {
            max_error = error;
        }
    }
    expect_true("flat response preserved", max_error < 0.01f, max_error);
}

static void test_short_and_invalid(void)
{
    const float x2[2] = {2.0f, 3.0f};
    const float y2[2] = {1.5f, -2.5f};
    float out2[2] = {0.0f, 0.0f};

    const uint32_t span = bode_fit_smooth(x2, y2, 2u, 7u, 1u, out2);
    expect_true("count<3 returns count", span == 2u, (float)span);
    expect_true("count<3 copies y", (out2[0] == 1.5f) && (out2[1] == -2.5f),
                0.0f);

    const float x[3] = {1.0f, 2.0f, 3.0f};
    const float y[3] = {0.0f, 0.0f, 0.0f};
    float out[3] = {0.0f, 0.0f, 0.0f};
    expect_true("null input rejected",
                bode_fit_smooth(NULL, y, 3u, 7u, 1u, out) == 0u, 0.0f);
    expect_true("too many points rejected",
                bode_fit_smooth(x, y, BODE_FIT_MAX_POINTS + 1u, 7u, 1u, out) ==
                    0u,
                0.0f);
}

int main(void)
{
    test_low_pass_smoothing();
    test_flat_response();
    test_short_and_invalid();

    if (s_failures != 0) {
        printf("%d bode_fit test(s) failed\n", s_failures);
        return 1;
    }
    printf("all bode_fit tests passed\n");
    return 0;
}
