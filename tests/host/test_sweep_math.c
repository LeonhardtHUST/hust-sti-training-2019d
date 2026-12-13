/**
 * @file    test_sweep_math.c
 * @brief   sweep_math.c 的主机回归（L2）。
 *
 * 不依赖 HAL，直接用主机 GCC 编译：
 *   gcc -std=c11 -Wall -Wextra -Werror -I app/inc \
 *       tests/host/test_sweep_math.c app/src/sweep_math.c -lm -o sweep_test
 */

#include <math.h>
#include <stdint.h>
#include <stdio.h>

#include "sweep_math.h"

static int s_failures;

static void expect_near(const char *label, float actual, float expected,
                        float tolerance)
{
    const float error = fabsf(actual - expected);
    if (!isfinite(error) || (error > tolerance)) {
        printf("FAIL %-30s actual=%10.4f expected=%10.4f err=%.4f\n",
               label, actual, expected, error);
        s_failures++;
    } else {
        printf("ok   %-30s actual=%10.4f expected=%10.4f err=%.4f\n",
               label, actual, expected, error);
    }
}

static void expect_u32(const char *label, uint32_t actual, uint32_t expected)
{
    if (actual != expected) {
        printf("FAIL %-30s actual=%lu expected=%lu\n",
               label, (unsigned long)actual, (unsigned long)expected);
        s_failures++;
    } else {
        printf("ok   %-30s actual=%lu\n", label, (unsigned long)actual);
    }
}

static void test_point_plan(void)
{
    expect_u32("points 10..1M @20/dec", sweep_point_count(10u, 1000000u, 20u), 101u);
    expect_u32("2 Hz..1 MHz high rounding", sweep_frequency_at(2u, 1000000u, 101u, 95u), 518861u);
    expect_u32("10 Hz..1 MHz mid", sweep_frequency_at(10u, 1000000u, 101u, 40u), 1000u);
    expect_u32("points 100..100k @20/dec",
               sweep_point_count(100u, 100000u, 20u), 61u);
    expect_u32("points invalid range",
               sweep_point_count(100u, 100u, 20u), 0u);
    expect_u32("point 0", sweep_frequency_at(100u, 100000u, 61u, 0u), 100u);
    expect_u32("point 30", sweep_frequency_at(100u, 100000u, 61u, 30u), 3162u);
    expect_u32("point last", sweep_frequency_at(100u, 100000u, 61u, 60u),
               100000u);
    expect_u32("point out of range", sweep_frequency_at(100u, 100000u, 61u, 61u),
               0u);
}

static void test_gain(void)
{
    expect_near("gain 1 -> 10", sweep_gain_db(1.0f, 10.0f), 20.0f, 0.001f);
    expect_near("gain 1 -> 0.1", sweep_gain_db(1.0f, 0.1f), -20.0f, 0.001f);
    expect_near("gain zero output", sweep_gain_db(1.0f, 0.0f),
                SWEEP_GAIN_FLOOR_DB, 0.001f);
    expect_near("gain invalid input", sweep_gain_db(0.0f, 1.0f),
                SWEEP_INVALID_RESULT, 0.0f);
}

static void test_cutoff(void)
{
    const sweep_gain_point_t points[] = {
        { 100u, 20.0f },
        { 1000u, 20.0f },
        { 10000u, 17.0f },
        { 100000u, 0.0f },
    };

    expect_near("cutoff exact point", sweep_cutoff_hz(points, 4u, 17.0f),
                10000.0f, 1.0f);
    expect_near("cutoff interpolated", sweep_cutoff_hz(points, 4u, 18.5f),
                3162.0f, 2.0f);
    expect_near("cutoff none", sweep_cutoff_hz(points, 4u, -10.0f),
                0.0f, 0.001f);
    expect_near("cutoff below first", sweep_cutoff_hz(points, 4u, 30.0f),
                0.0f, 0.001f);

    const sweep_gain_point_t band[] = {
        {100u, 30.0f}, {1000u, 40.0f}, {10000u, 37.0f}, {100000u, 20.0f},
    };
    expect_near("ignore low-side attenuation", sweep_cutoff_hz(band, 4u, 37.0f),
                10000.0f, 0.01f);
    float mid, low, high;
    sweep_band_edges(band, 4u, &mid, &low, &high);
    expect_near("direct mid", mid, 40.0f, 0.001f);
    expect_near("low edge", low, 501.187f, 0.01f);
    expect_near("high edge", high, 10000.0f, 0.01f);

    const sweep_gain_point_t ripple[] = {
        {10u, 25.0f}, {100u, 41.0f}, {250u, 37.0f}, {500u, 39.0f},
        {2000u, 41.0f}, {4000u, 37.0f}, {8000u, 50.0f}, {16000u, 20.0f},
    };
    sweep_band_edges(ripple, 8u, &mid, &low, &high);
    expect_near("log-interpolated mid", mid, 40.0f, 0.001f);
    expect_near("nearest low", low, 250.0f, 0.01f);
    expect_near("nearest high", high, 4000.0f, 0.01f);
    sweep_band_edges(ripple, 4u, &mid, &low, &high);
    expect_near("missing mid", mid, SWEEP_INVALID_RESULT, 0.0f);
    expect_near("missing low", low, 0.0f, 0.0f);
    expect_near("missing high", high, 0.0f, 0.0f);
}

static void test_resistance(void)
{
    expect_near("input resistance", sweep_input_resistance_ohm(2.0f, 1.0f, 1000.0f),
                1000.0f, 0.001f);
    expect_near("input resistance invalid",
                sweep_input_resistance_ohm(1.0f, 1.0f, 1000.0f),
                SWEEP_INVALID_RESULT, 0.0f);
    expect_near("output resistance",
                sweep_output_resistance_ohm(2.0f, 1.0f, 1000.0f),
                1000.0f, 0.001f);
    expect_near("output resistance invalid",
                sweep_output_resistance_ohm(1.0f, 0.0f, 1000.0f),
                SWEEP_INVALID_RESULT, 0.0f);
}

int main(void)
{
    test_point_plan();
    test_gain();
    test_cutoff();
    test_resistance();

    if (s_failures != 0) {
        printf("%d check(s) failed\n", s_failures);
        return 1;
    }
    printf("all checks passed\n");
    return 0;
}
