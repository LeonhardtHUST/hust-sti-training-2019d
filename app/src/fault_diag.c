/**
 * @file    fault_diag.c
 * @brief   故障范式动态分析：特征提取 + 模板评分 + 歧义合并。
 *
 * 电阻判定使用 docs/simulation/resistor-matrix.md 的三板端口模型。
 * 正常态和电容故障继续按扫频形状评分。
 */

#include <float.h>
#include <math.h>
#include <stddef.h>

#include "fault_diag.h"

#define FD_NA_LOW   1.0f
#define FD_NA_HIGH  1.0e9f
#define FD_WEIGHT_RIN   3.0f
#define FD_WEIGHT_ROUT  3.0f
#define FD_WEIGHT_GAIN  3.0f
#define FD_WEIGHT_LOW   2.0f
#define FD_WEIGHT_HF    1.0f
#define FD_WEIGHT_FH    1.0f

typedef struct {
    fault_code_t code;
    float rin_lo, rin_hi;
    float rout_lo, rout_hi;
    float gain_lo, gain_hi;
    float low_lo, low_hi;
    float hf_lo, hf_hi;
    float fh_lo, fh_hi;
} fault_template_t;

/* 三板正常工作点随 β 改变，放大状态共享 Rin/Rout 的容许范围。 */
static const fault_template_t s_templates[] = {
    {FAULT_NONE,       750.0f, 3300.0f, 1700.0f, 6100.0f,  35.0f,  52.0f,  5.0f, 13.0f, -0.2f, 0.8f, FD_NA_LOW, FD_NA_HIGH},
    {FAULT_C1_OPEN,  45000.0f,  1.0e15f, 1400.0f, 2800.0f,-200.0f, -30.0f, 10.0f, 90.0f, -5.0f, 5.0f, FD_NA_LOW, FD_NA_HIGH},
    {FAULT_C2_OPEN,   5000.0f,16000.0f, 1400.0f, 2800.0f,   2.0f,   9.0f, -1.0f,  2.0f, -5.0f, 5.0f, FD_NA_LOW, FD_NA_HIGH},
    {FAULT_C2_DOUBLE,  750.0f, 3300.0f, 1700.0f, 6100.0f,  35.0f,  52.0f,  2.0f,  6.5f, -5.0f, 5.0f, FD_NA_LOW, FD_NA_HIGH},
    {FAULT_C3_OPEN,    750.0f, 3300.0f, 1700.0f, 6100.0f,  35.0f,  52.0f,  5.0f, 13.0f, -0.6f, 0.05f, FD_NA_LOW, FD_NA_HIGH},
    {FAULT_C3_DOUBLE,  750.0f, 3300.0f, 1700.0f, 6100.0f,  35.0f,  52.0f,  5.0f, 13.0f,  0.8f, 3.0f, 50000.0f, 100000.0f},
};

static const char *const s_codes[] = {
    "NONE", "R1_OPEN", "R1_SHORT", "R2_OPEN", "R2_SHORT", "R3_OPEN",
    "R3_SHORT", "R4_OPEN", "R4_SHORT", "C1_OPEN", "C2_OPEN", "C2_DOUBLE",
    "C3_OPEN", "C3_DOUBLE", "R2O_R4S", "UNKNOWN", "R1S_R2S",
};

static const char *const s_labels[] = {
    "NO FAULT", "R1 OPEN", "R1 SHORT", "R2 OPEN", "R2 SHORT", "R3 OPEN",
    "R3 SHORT", "R4 OPEN", "R4 SHORT", "C1 OPEN", "C2 OPEN", "C2 X2",
    "C3 OPEN", "C3 X2", "R2OPEN/R4SHORT", "UNCERTAIN", "R1SHORT/R2SHORT",
};

static const char *const s_labels_zh[] = {
    "未检出故障", "R1 开路", "R1 短路", "R2 开路", "R2 短路", "R3 开路",
    "R3 短路", "R4 开路", "R4 短路", "C1 开路", "C2 开路", "C2 容量翻倍",
    "C3 开路", "C3 容量翻倍", "R2 开路/R4 短路", "证据不足", "R1 短路/R2 短路",
};

static bool finite_positive(float value)
{
    return isfinite(value) && (value > 0.0f);
}

bool fault_diag_extract(const fault_diag_input_t *input,
                        fault_diag_features_t *features)
{
    if ((input == NULL) || (features == NULL)) {
        return false;
    }

    fault_diag_features_t out;
    out.rin_ohm = finite_positive(input->rin_ohm) ? input->rin_ohm : 0.0f;
    out.rout_ohm = finite_positive(input->rout_ohm) ? input->rout_ohm : 0.0f;
    out.gain_mid_db = -FLT_MAX;
    out.gain_low_db = 0.0f;
    out.gain_ref_db = 0.0f;
    out.gain_high_db = 0.0f;
    out.low_shape_db = 0.0f;
    out.hf_droop_db = 0.0f;
    out.f_low_hz = 0.0f;
    out.f_high_hz = 0.0f;
    out.valid_mask = 0u;

    if (out.rin_ohm > 0.0f) {
        out.valid_mask |= FAULT_VALID_RIN;
    }
    if (out.rout_ohm > 0.0f) {
        out.valid_mask |= FAULT_VALID_ROUT;
    }

    const fault_diag_point_t *points = input->points;
    const uint32_t count = input->point_count;
    if ((points == NULL) || (count < 3u) || (count > FAULT_DIAG_MAX_POINTS)) {
        *features = out;
        return false;
    }

    sweep_band_edges(points, count, &out.gain_mid_db, &out.f_low_hz, &out.f_high_hz);
    if (out.gain_mid_db == SWEEP_INVALID_RESULT) {
        *features = out;
        return false;
    }
    out.gain_ref_db = out.gain_mid_db;
    out.valid_mask |= FAULT_VALID_GAIN;

    /* 扩展到 2 Hz 后仍按模板的 100 Hz 测点计算滚降。 */
    const float low = sweep_gain_at(points, count, 100u);
    if (low != SWEEP_INVALID_RESULT) {
        out.gain_low_db = low;
        out.low_shape_db = out.gain_mid_db - low;
        out.valid_mask |= FAULT_VALID_LOW;
    }

    const uint32_t f_max = points[count - 1u].freq_hz;
    const uint32_t high_probe = (f_max < 50000u) ? f_max : 50000u;
    const float high = sweep_gain_at(points, count, high_probe);
    const float mid_ref = sweep_gain_at(points, count, 3000u);
    if ((mid_ref != SWEEP_INVALID_RESULT) && (high != SWEEP_INVALID_RESULT)) {
        out.gain_high_db = high;
        out.hf_droop_db = mid_ref - high;
        if (f_max >= 20000u) {
            out.valid_mask |= FAULT_VALID_HIGH;
        }
    }

    *features = out;
    return true;
}

/** @brief 电阻类特征按 log10 距离扣分，避免 1e15 量级把越界变得无关紧要。 */
static void score_log_range(bool valid, float value, float lo, float hi,
                            float weight, float *score, float *total)
{
    if (!valid || (weight <= 0.0f)) {
        return;
    }
    *total += weight;

    if ((value >= lo) && (value <= hi)) {
        *score += weight;
        return;
    }

    /* 0.5 decade 的偏差就扣满，1 kΩ 与 15 kΩ 不会互相“擦边命中”。 */
    float decades;
    if (value < lo) {
        decades = log10f(lo / value);
    } else {
        decades = log10f(value / hi);
    }
    if (!isfinite(decades) || (decades < 0.0f)) {
        decades = 1.0f;
    }
    float penalty = decades / 0.5f;
    if (penalty > 1.0f) {
        penalty = 1.0f;
    }
    *score += weight * (1.0f - penalty);
}

/** @brief 单特征打分：区间内得满分，越界按相对距离扣分。 */
static void score_range(bool valid, float value, float lo, float hi,
                        float weight, float *score, float *total)
{
    if (!valid || (weight <= 0.0f)) {
        return;
    }
    *total += weight;

    if (value >= lo && value <= hi) {
        *score += weight;
        return;
    }

    /* fH=0 表示“高于扫频上限”，对 FD_NA_HIGH 模板视为命中。 */
    if ((value == 0.0f) && (hi >= FD_NA_HIGH)) {
        *score += weight;
        return;
    }

    const float span = (hi > lo) ? (hi - lo) : 1.0f;
    const float distance = (value < lo) ? (lo - value) : (value - hi);
    const float penalty = distance / span;
    *score += weight * (1.0f - ((penalty > 1.0f) ? 1.0f : penalty));
}

/** @brief 返回 0..100 的匹配度。 */
static float template_score(const fault_diag_features_t *f,
                            const fault_template_t *t)
{
    float score = 0.0f;
    float total = 0.0f;
    const bool have_rin = (f->valid_mask & FAULT_VALID_RIN) != 0u;
    const bool have_rout = (f->valid_mask & FAULT_VALID_ROUT) != 0u;
    const bool have_gain = (f->valid_mask & FAULT_VALID_GAIN) != 0u;
    const bool have_low = (f->valid_mask & FAULT_VALID_LOW) != 0u;
    const bool have_high = (f->valid_mask & FAULT_VALID_HIGH) != 0u;

    score_log_range(have_rin, f->rin_ohm, t->rin_lo, t->rin_hi,
                    FD_WEIGHT_RIN, &score, &total);
    score_log_range(have_rout, f->rout_ohm, t->rout_lo, t->rout_hi,
                    FD_WEIGHT_ROUT, &score, &total);
    score_range(have_gain, f->gain_mid_db, t->gain_lo, t->gain_hi,
                FD_WEIGHT_GAIN, &score, &total);
    score_range(have_low, f->low_shape_db, t->low_lo, t->low_hi,
                FD_WEIGHT_LOW, &score, &total);
    score_range(have_high, f->hf_droop_db, t->hf_lo, t->hf_hi,
                FD_WEIGHT_HF, &score, &total);
    score_range(have_high, f->f_high_hz, t->fh_lo, t->fh_hi,
                FD_WEIGHT_FH, &score, &total);

    if (total <= 0.0f) {
        return 0.0f;
    }
    const float pct = 100.0f * (score / total);
    if (pct < 0.0f) {
        return 0.0f;
    }
    return (pct > 100.0f) ? 100.0f : pct;
}

static bool same_pair(fault_code_t a, fault_code_t b,
                      fault_code_t x, fault_code_t y)
{
    return ((a == x) && (b == y)) || ((a == y) && (b == x));
}

/* Rin 取三板仿真样本外的余量，短路时另计 C1 容差。弱输出的
 * Rout、滚降和截止频率容易由噪声决定，故只用 Rin 和 1 kHz 增益。
 * 这些窗口和置信度是待实板校准的工程值。 */
static fault_code_t resistor_fault(float rin, float gain_db)
{
    if (rin >= 90.0f && rin <= 140.0f && gain_db <= 8.0f) {
        return FAULT_R2O_R4S;
    }
    if (gain_db > -10.0f) {
        return FAULT_UNKNOWN;
    }
    if (rin >= 12.0f && rin <= 22.0f) {
        return FAULT_R1S_R2S;
    }
    if (rin >= 165.0f && rin <= 220.0f) {
        return FAULT_R3_OPEN;
    }
    if (rin >= 750.0f && rin <= 3300.0f) {
        return FAULT_R3_SHORT;
    }
    if (rin >= 9900.0f && rin <= 12300.0f) {
        return FAULT_R4_OPEN;
    }
    if (rin >= 13500.0f && rin <= 16500.0f) {
        return FAULT_R1_OPEN;
    }
    return FAULT_UNKNOWN;
}

bool fault_diag_classify(const fault_diag_features_t *features,
                         const fault_diag_features_t *baseline,
                         fault_diag_result_t *result)
{
    if ((features == NULL) || (result == NULL) ||
        ((features->valid_mask & (FAULT_VALID_RIN | FAULT_VALID_ROUT |
                                  FAULT_VALID_GAIN)) == 0u)) {
        return false;
    }

    *result = (fault_diag_result_t){
        .features = *features,
        .code = FAULT_UNKNOWN,
        .runner_up = FAULT_UNKNOWN
    };
    const uint32_t required = FAULT_VALID_RIN | FAULT_VALID_GAIN;
    if ((features->valid_mask & required) != required ||
        !finite_positive(features->rin_ohm) || !isfinite(features->gain_mid_db)) {
        return true;
    }
    if (features->rin_ohm < 500.0f ||
        (features->gain_mid_db <= -10.0f && features->rin_ohm < 45000.0f)) {
        result->code = resistor_fault(features->rin_ohm, features->gain_mid_db);
        if (result->code == FAULT_R1S_R2S || result->code == FAULT_R2O_R4S) {
            result->flags = FAULT_FLAG_AMBIGUOUS;
            result->confidence = 65u;
        } else if (result->code != FAULT_UNKNOWN) {
            result->confidence = 80u;
        }
        return true;
    }

    fault_code_t best_code = FAULT_UNKNOWN;
    fault_code_t second_code = FAULT_UNKNOWN;
    float best = -1.0f;
    float second = -1.0f;

    const uint32_t template_count =
        (uint32_t)(sizeof(s_templates) / sizeof(s_templates[0]));
    for (uint32_t i = 0u; i < template_count; i++) {
        const float pct = template_score(features, &s_templates[i]);
        if (pct > best) {
            second = best;
            second_code = best_code;
            best = pct;
            best_code = s_templates[i].code;
        } else if (pct > second) {
            second = pct;
            second_code = s_templates[i].code;
        }
    }

    result->code = best_code;
    result->confidence = (best < 0.0f) ? 0u : (uint8_t)(best + 0.5f);
    result->runner_up = second_code;
    result->runner_up_confidence =
        (second < 0.0f) ? 0u : (uint8_t)(second + 0.5f);

    if (baseline != NULL) {
        result->flags |= FAULT_FLAG_BASELINE;
    }

    /* 证据太弱：宁可报 UNKNOWN，也不把噪声硬塞进某个模板。 */
    if (best < 45.0f) {
        result->code = FAULT_UNKNOWN;
        result->confidence = (best < 0.0f) ? 0u : (uint8_t)(best + 0.5f);
        return true;
    }

    /*
     * C3 开路与正常态只差高频跌落：标称 0.31 dB vs -0.04 dB。没有基线时
     * 用 0.05 dB 细阈值；有基线时比较相对变化，避免通道频响漂移误判。
     */
    if (same_pair(best_code, second_code, FAULT_C3_OPEN, FAULT_NONE) &&
        ((best - second) < 12.0f)) {
        bool c3_open;
        if ((baseline != NULL) &&
            ((baseline->valid_mask & FAULT_VALID_HIGH) != 0u)) {
            c3_open = (baseline->hf_droop_db - features->hf_droop_db) > 0.15f;
        } else {
            c3_open = features->hf_droop_db < 0.05f;
        }
        result->code = c3_open ? FAULT_C3_OPEN : FAULT_NONE;
        result->confidence = c3_open ? 62u : 58u;
        result->runner_up = c3_open ? FAULT_NONE : FAULT_C3_OPEN;
        result->runner_up_confidence = 55u;
        result->flags |= FAULT_FLAG_AMBIGUOUS;
        if (!c3_open) {
            result->flags |= FAULT_FLAG_C1_DOUBLE_UNOBSERVABLE;
        }
        return true;
    }

    /* C2 翻倍与正常态靠低频滚降区分；并列时再用基线差值确认。 */
    if (same_pair(best_code, second_code, FAULT_C2_DOUBLE, FAULT_NONE) &&
        ((best - second) < 8.0f)) {
        bool doubled;
        if ((baseline != NULL) &&
            ((baseline->valid_mask & FAULT_VALID_LOW) != 0u)) {
            doubled = (baseline->low_shape_db - features->low_shape_db) > 2.0f;
        } else {
            doubled = features->low_shape_db < 6.5f;
        }
        result->code = doubled ? FAULT_C2_DOUBLE : FAULT_NONE;
        result->confidence = doubled ? 65u : 70u;
        result->runner_up = doubled ? FAULT_NONE : FAULT_C2_DOUBLE;
        result->flags |= FAULT_FLAG_AMBIGUOUS;
        return true;
    }

    if (result->code == FAULT_NONE) {
        result->flags |= FAULT_FLAG_C1_DOUBLE_UNOBSERVABLE;
    }
    return true;
}

bool fault_diag_run(const fault_diag_input_t *input,
                    const fault_diag_features_t *baseline,
                    fault_diag_result_t *result)
{
    if ((input == NULL) || (result == NULL)) {
        return false;
    }
    fault_diag_features_t features;
    if (!fault_diag_extract(input, &features)) {
        return false;
    }
    return fault_diag_classify(&features, baseline, result);
}

const char *fault_diag_code(fault_code_t code)
{
    const unsigned index = (unsigned)code;
    const unsigned count = (unsigned)(sizeof(s_codes) / sizeof(s_codes[0]));
    return (index < count) ? s_codes[index] : s_codes[FAULT_UNKNOWN];
}

const char *fault_diag_label(fault_code_t code)
{
    const unsigned index = (unsigned)code;
    const unsigned count = (unsigned)(sizeof(s_labels) / sizeof(s_labels[0]));
    return (index < count) ? s_labels[index] : s_labels[FAULT_UNKNOWN];
}

const char *fault_diag_label_zh(fault_code_t code)
{
    const unsigned index = (unsigned)code;
    const unsigned count =
        (unsigned)(sizeof(s_labels_zh) / sizeof(s_labels_zh[0]));
    return (index < count) ? s_labels_zh[index] : s_labels_zh[FAULT_UNKNOWN];
}
