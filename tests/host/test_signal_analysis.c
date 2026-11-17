/**
 * @file    test_signal_analysis.c
 * @brief   signal_analysis 的主机回归（L2）：合成正弦 → 分析 → 对照期望值。
 *
 * 不依赖 HAL，直接用主机 GCC 编译：
 *   gcc -std=c11 -Wall -Wextra -Werror -I Core/Inc \
 *       tests/host/test_signal_analysis.c Core/Src/signal_analysis.c -lm -o sa_test
 *
 * 覆盖：Vpp / 直流偏置、相位差大小（0° / 60° / 90° / 180°）、交换两路输入后读数不变、
 *       非法输入（空指针、count 不符）。
 */

#include <math.h>
#include <stdio.h>
#include <stdint.h>

#include "signal_analysis.h"

#define TEST_SAMPLES  ACQ_SAMPLES_PER_CHANNEL
#define TEST_PERIOD   ACQ_SAMPLES_PER_PERIOD

static uint16_t s_ch1[TEST_SAMPLES];
static uint16_t s_ch2[TEST_SAMPLES];

static int s_failures;

static uint16_t volts_to_code(float volts)
{
    long code = lroundf(volts / SA_VOLTS_PER_COUNT);
    if (code < 0) {
        code = 0;
    }
    if (code > 4095) {
        code = 4095;
    }
    return (uint16_t)code;
}

/** @brief 合成一帧：CH2 相对 CH1 滞后 phase_deg 度。 */
static void make_frame(uint16_t *ch1, uint16_t *ch2,
                       float dc1, float amp1, float dc2, float amp2, float phase_deg)
{
    const float radians_per_sample = 2.0f * SIG_PI / (float)TEST_PERIOD;
    const float phase_rad = phase_deg * SIG_PI / 180.0f;

    for (uint32_t n = 0u; n < TEST_SAMPLES; n++) {
        float angle = radians_per_sample * (float)n;
        ch1[n] = volts_to_code(dc1 + amp1 * sinf(angle));
        ch2[n] = volts_to_code(dc2 + amp2 * sinf(angle - phase_rad));
    }
}

static void expect_near(const char *label, float actual, float expected, float tolerance)
{
    float error = fabsf(actual - expected);
    if (error > tolerance) {
        printf("FAIL %-28s actual=%9.4f expected=%9.4f err=%.4f > %.4f\n",
               label, actual, expected, error, tolerance);
        s_failures++;
    } else {
        printf("ok   %-28s actual=%9.4f expected=%9.4f err=%.4f\n",
               label, actual, expected, error);
    }
}

static void analyse(const uint16_t *ch1, const uint16_t *ch2, sa_result_t *result)
{
    acq_frame_t frame = { ch1, ch2, TEST_SAMPLES };
    sa_channels_analyse(&frame, result);
}

int main(void)
{
    sa_result_t result;
    sa_result_t swapped;

    /* 验收信号：CH1 1.0–2.5 V（Vpp 1.5 V，直流 1.75 V），
     * CH2 0–2.0 V（Vpp 2.0 V，直流 1.0 V），CH2 滞后 60°。 */
    make_frame(s_ch1, s_ch2, 1.75f, 0.75f, 1.0f, 1.0f, 60.0f);
    analyse(s_ch1, s_ch2, &result);
    analyse(s_ch2, s_ch1, &swapped);

    expect_near("CH1 Vpp (V)", result.channel[0].vpp, 1.5f, 0.01f);
    expect_near("CH1 DC (V)", result.channel[0].dc_offset, 1.75f, 0.005f);
    expect_near("CH2 Vpp (V)", result.channel[1].vpp, 2.0f, 0.01f);
    expect_near("CH2 DC (V)", result.channel[1].dc_offset, 1.0f, 0.005f);
    expect_near("phase 60deg (deg)", result.phase_deg, 60.0f, 0.5f);
    expect_near("phase swapped (deg)", swapped.phase_deg, 60.0f, 0.5f);

    /* 0° / 90° / 180°：验证值域是 0–180，不出现负值。 */
    make_frame(s_ch1, s_ch2, 1.5f, 1.0f, 1.5f, 1.0f, 0.0f);
    analyse(s_ch1, s_ch2, &result);
    expect_near("phase 0deg (deg)", result.phase_deg, 0.0f, 0.5f);

    make_frame(s_ch1, s_ch2, 1.5f, 1.0f, 1.5f, 1.0f, 90.0f);
    analyse(s_ch1, s_ch2, &result);
    expect_near("phase 90deg (deg)", result.phase_deg, 90.0f, 0.5f);
    analyse(s_ch2, s_ch1, &swapped);
    expect_near("phase 90deg swapped (deg)", swapped.phase_deg, 90.0f, 0.5f);

    make_frame(s_ch1, s_ch2, 1.5f, 1.0f, 1.5f, 1.0f, 180.0f);
    analyse(s_ch1, s_ch2, &result);
    expect_near("phase 180deg (deg)", result.phase_deg, 180.0f, 0.5f);

    /* 超前与滞后同值：CH2 超前 60° 应得到与滞后一致的读数。 */
    make_frame(s_ch1, s_ch2, 1.75f, 0.75f, 1.0f, 1.0f, -60.0f);
    analyse(s_ch1, s_ch2, &result);
    expect_near("phase lead 60deg (deg)", result.phase_deg, 60.0f, 0.5f);

    /* 值域不变量：任何合法帧都不能给出负值或超过 180°。 */
    if ((result.phase_deg < 0.0f) || (result.phase_deg > 180.0f)) {
        printf("FAIL phase out of range: %.4f\n", result.phase_deg);
        s_failures++;
    }

    /* 非法输入：空指针与 count 不符都应返回 SA_INVALID_RESULT。 */
    {
        acq_frame_t null_frame = { NULL, NULL, 0u };
        acq_frame_t short_frame = { s_ch1, s_ch2, TEST_SAMPLES - 1u };

        sa_channels_analyse(&null_frame, &result);
        expect_near("null frame phase", result.phase_deg, SA_INVALID_RESULT, 0.0f);
        expect_near("null frame CH1 Vpp", result.channel[0].vpp, SA_INVALID_RESULT, 0.0f);

        sa_channels_analyse(&short_frame, &result);
        expect_near("short frame phase", result.phase_deg, SA_INVALID_RESULT, 0.0f);

        expect_near("sa_phase_difference(NULL)",
                    sa_phase_difference(NULL, &result), SA_INVALID_RESULT, 0.0f);
    }

    if (s_failures != 0) {
        printf("\n%d check(s) failed\n", s_failures);
        return 1;
    }
    printf("\nall checks passed\n");
    return 0;
}
