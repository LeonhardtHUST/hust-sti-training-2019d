/**
 * @file    test_fault_diag.c
 * @brief   fault_diag.c 的主机回归（L2）。
 *
 * 电阻样本来自 docs/simulation/resistor-matrix.md，电容样本见 docs/DUT-ANALYSIS.md。
 * 测试只编译纯 C 模块，不需要 HAL 或开发板：
 *   gcc -std=c11 -Wall -Wextra -Werror -I app/inc \
 *       tests/host/test_fault_diag.c app/src/fault_diag.c app/src/sweep_math.c -lm
 */

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "fault_diag.h"

static int s_failures;

static fault_diag_features_t make_features(float rin, float rout, float mid,
                                           float low_shape, float hf,
                                           float f_high)
{
    fault_diag_features_t f;
    memset(&f, 0, sizeof(f));
    f.rin_ohm = rin;
    f.rout_ohm = rout;
    f.gain_mid_db = mid;
    f.gain_low_db = mid - low_shape;
    f.gain_ref_db = mid;
    f.gain_high_db = mid - hf;
    f.low_shape_db = low_shape;
    f.hf_droop_db = hf;
    f.f_low_hz = 0.0f;
    f.f_high_hz = f_high;
    f.valid_mask = FAULT_VALID_RIN | FAULT_VALID_ROUT | FAULT_VALID_GAIN |
                   FAULT_VALID_LOW | FAULT_VALID_HIGH;
    return f;
}

static void expect_case(const char *label, fault_code_t expected, float rin,
                        float rout, float mid, float low_shape, float hf,
                        float f_high)
{
    fault_diag_features_t features =
        make_features(rin, rout, mid, low_shape, hf, f_high);
    fault_diag_result_t result;
    memset(&result, 0, sizeof(result));
    if (!fault_diag_classify(&features, NULL, &result)) {
        printf("FAIL %-12s classify returned false\n", label);
        s_failures++;
        return;
    }
    if (result.code != expected) {
        printf("FAIL %-12s got %-10s expected %-10s conf=%u runner=%s(%u)\n",
               label, fault_diag_code(result.code), fault_diag_code(expected),
               (unsigned)result.confidence,
               fault_diag_code(result.runner_up),
               (unsigned)result.runner_up_confidence);
        s_failures++;
        return;
    }
    printf("ok   %-12s %-10s conf=%3u runner=%s(%u)\n", label,
           fault_diag_code(result.code), (unsigned)result.confidence,
           fault_diag_code(result.runner_up),
           (unsigned)result.runner_up_confidence);
}

static void test_templates(void)
{
    expect_case("normal", FAULT_NONE, 2064.1f, 2817.8f, 43.9f, 9.30f, 0.31f,
                0.0f);
    expect_case("normal low B", FAULT_NONE, 827.4f, 5464.0f, 42.6f, 9.30f, 0.31f,
                0.0f);
    expect_case("c1 open", FAULT_C1_OPEN, 1.5e11f, 1918.0f, -77.92f, 56.95f,
                -23.0f, 0.0f);
    expect_case("c2 open", FAULT_C2_OPEN, 10533.0f, 1999.0f, 5.86f, 0.00f,
                0.37f, 0.0f);
    expect_case("c2 x2", FAULT_C2_DOUBLE, 2106.0f, 1924.0f, 43.84f, 4.72f,
                0.33f, 0.0f);
    expect_case("c3 open", FAULT_C3_OPEN, 2161.0f, 1927.0f, 43.85f, 9.31f,
                -0.04f, 0.0f);
    expect_case("c3 x2", FAULT_C3_DOUBLE, 2161.0f, 1927.0f, 43.82f, 9.29f,
                1.18f, 87887.0f);
}

static void test_three_board_resistors(void)
{
    /* 1 kHz 数值来自三板仿真。零输出进入扫频后为 -120 dB，Rout 缺失用 0。 */
    const struct {
        float rin, rout, gain;
        fault_code_t code;
    } cases[] = {
        {15001.6f, 0.0f, -120.0f, FAULT_R1_OPEN},
        {16.0f, 0.0f, -109.8f, FAULT_R1S_R2S},
        {122.7f, 1070.2f, -0.2f, FAULT_R2O_R4S},
        {122.7f, 0.0f, 4.3f, FAULT_R2O_R4S},
        {16.0f, 0.0f, -120.0f, FAULT_R1S_R2S},
        {191.0f, 0.0f, -35.2f, FAULT_R3_OPEN},
        {2175.9f, 0.0f, -120.0f, FAULT_R3_SHORT},
        {865.2f, 0.0f, -120.0f, FAULT_R3_SHORT},
        {2932.9f, 0.0f, -120.0f, FAULT_R3_SHORT},
        {11122.0f, 0.0f, -120.0f, FAULT_R4_OPEN},
        {104.4f, 0.0f, -120.0f, FAULT_R2O_R4S},
        {140.5f, 0.0f, -35.0f, FAULT_UNKNOWN},
        {16.0f, 10.0f, 43.9f, FAULT_UNKNOWN},
        {0.0f, 1070.2f, -120.0f, FAULT_UNKNOWN},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        const fault_diag_point_t points[] = {
            {100u, -30.0f}, {1000u, cases[i].gain}, {50000u, -90.0f}
        };
        const fault_diag_input_t input = {cases[i].rin, cases[i].rout, points, 3u};
        fault_diag_result_t result = {0};
        const bool ambiguous = cases[i].code == FAULT_R1S_R2S ||
                               cases[i].code == FAULT_R2O_R4S;
        if (!fault_diag_run(&input, NULL, &result) || result.code != cases[i].code ||
            ((result.flags & FAULT_FLAG_AMBIGUOUS) != 0u) != ambiguous ||
            ((result.features.valid_mask & FAULT_VALID_ROUT) != 0u) != (cases[i].rout > 0.0f)) {
            printf("FAIL three-board sample %zu: %s flags=%u\n", i,
                   fault_diag_code(result.code), (unsigned)result.flags);
            ++s_failures;
        }
    }
    if (strcmp(fault_diag_code(FAULT_R1S_R2S), "R1S_R2S") != 0 ||
        strcmp(fault_diag_label_zh(FAULT_R1S_R2S), "R1 短路/R2 短路") != 0) {
        puts("FAIL shared short code/label");
        ++s_failures;
    }
}

static void test_c1_double_unobservable(void)
{
    fault_diag_features_t features =
        make_features(2159.0f, 1927.0f, 43.84f, 9.21f, 0.31f, 0.0f);
    fault_diag_result_t result;
    memset(&result, 0, sizeof(result));
    if (!fault_diag_classify(&features, NULL, &result) ||
        (result.code != FAULT_NONE) ||
        ((result.flags & FAULT_FLAG_C1_DOUBLE_UNOBSERVABLE) == 0u)) {
        printf("FAIL c1 x2: code=%s flags=0x%02x\n",
               fault_diag_code(result.code), (unsigned)result.flags);
        s_failures++;
        return;
    }
    printf("ok   c1 x2        %-10s flags=0x%02x (unobservable)\n",
           fault_diag_code(result.code), (unsigned)result.flags);
}

static void test_extract(void)
{
    const fault_diag_point_t points[] = {
        {10u, 15.0f}, {100u, 34.54f}, {200u, 39.10f}, {500u, 42.20f}, {1000u, 43.54f},
        {3000u, 43.81f}, {10000u, 43.81f}, {50000u, 43.51f},
        {100000u, 42.61f}, {185000u, 40.54f}, {250000u, 39.00f},
    };
    const fault_diag_input_t input = {
        .rin_ohm = 2161.0f,
        .rout_ohm = 1927.0f,
        .points = points,
        .point_count = (uint32_t)(sizeof(points) / sizeof(points[0])),
    };
    fault_diag_features_t features;
    if (!fault_diag_extract(&input, &features)) {
        printf("FAIL extract returned false\n");
        s_failures++;
        return;
    }

    const float checks[][3] = {
        {features.gain_mid_db, 43.54f, 0.05f},
        {features.gain_low_db, 34.54f, 0.05f},
        {features.low_shape_db, 9.00f, 0.06f},
        {features.hf_droop_db, 0.30f, 0.06f},
        {features.f_low_hz, 306.1f, 1.0f},
        {features.f_high_hz, 185000.0f, 1.0f},
    };
    for (unsigned i = 0u; i < (unsigned)(sizeof(checks) / sizeof(checks[0])); i++) {
        if (fabsf(checks[i][0] - checks[i][1]) > checks[i][2]) {
            printf("FAIL extract check %u: got %.4f expected %.4f\n", i,
                   (double)checks[i][0], (double)checks[i][1]);
            s_failures++;
        }
    }
    fault_diag_input_t narrow = input;
    narrow.point_count -= 2u;
    fault_diag_features_t limited;
    if (!fault_diag_extract(&narrow, &limited) || limited.f_high_hz != 0.0f) {
        printf("FAIL extract expected no crossing below 100 kHz\n");
        s_failures++;
    }
    narrow.point_count = 4u;
    fault_diag_features_t invalid;
    if (fault_diag_extract(&narrow, &invalid) || (invalid.valid_mask & FAULT_VALID_GAIN)) {
        printf("FAIL extract accepted missing 1 kHz reference\n");
        s_failures++;
    }
    printf("ok   extract       mid=%.2f low=%.2f shape=%.2f hf=%.2f fL=%.1f fH=%.1f\n",
           (double)features.gain_mid_db, (double)features.gain_low_db,
           (double)features.low_shape_db, (double)features.hf_droop_db,
           (double)features.f_low_hz, (double)features.f_high_hz);
}

static void test_baseline_c3(void)
{
    const fault_diag_features_t normal =
        make_features(2161.0f, 1927.0f, 43.84f, 9.30f, 0.31f, 0.0f);
    const fault_diag_features_t open =
        make_features(2161.0f, 1927.0f, 43.85f, 9.31f, 0.10f, 0.0f);
    fault_diag_result_t result;
    memset(&result, 0, sizeof(result));
    if (!fault_diag_classify(&open, &normal, &result) ||
        (result.code != FAULT_C3_OPEN) ||
        ((result.flags & FAULT_FLAG_BASELINE) == 0u)) {
        printf("FAIL baseline c3: code=%s flags=0x%02x\n",
               fault_diag_code(result.code), (unsigned)result.flags);
        s_failures++;
        return;
    }
    printf("ok   baseline c3   %-10s flags=0x%02x\n",
           fault_diag_code(result.code), (unsigned)result.flags);
}

static void test_reject(void)
{
    fault_diag_features_t features;
    memset(&features, 0, sizeof(features));
    fault_diag_result_t result;
    if (fault_diag_classify(&features, NULL, &result)) {
        printf("FAIL empty features accepted\n");
        s_failures++;
    } else {
        printf("ok   reject empty\n");
    }
}

int main(void)
{
    test_templates();
    test_three_board_resistors();
    test_c1_double_unobservable();
    test_extract();
    test_baseline_c3();
    test_reject();

    if (s_failures != 0) {
        printf("%d failure(s)\n", s_failures);
        return 1;
    }
    printf("all fault_diag tests passed\n");
    return 0;
}
