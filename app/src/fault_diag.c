/**
 * @file    fault_diag.c
 * @brief   故障范式动态分析：特征提取 + 模板评分 + 歧义合并。
 *
 * 设计要点：
 *   1. 只用可观测的端口量：1 kHz 的 Rin/Rout，以及 100 Hz-100 kHz 的
 *      幅频曲线。模板来自 docs/DUT-ANALYSIS.md 的直流/小信号推导和
 *      ngspice 标称网表（Vcc=12 V、β=200）。
 *   2. 每个模板给出 6 个区间（Rin、Rout、中频增益、低频滚降、高频跌落、
 *      高端截止）。命中得分，越界按距离扣分，缺失特征不计权重。
 *   3. R2 开路与 R4 短路在现有端口上几乎完全同构（都进入饱和，Rin/Rout
 *      只差几欧），算法返回合并码 R2O_R4S，不硬猜。
 *   4. C1 容量翻倍只把 8 Hz 的低频极点移到 4 Hz，100 Hz 以上不可观测；
 *      算法不把它映射到别的故障，NORMAL 结果带
 *      FAULT_FLAG_C1_DOUBLE_UNOBSERVABLE 提示。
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

/*
 * 模板区间按标称网表的 ngspice 结果留出电阻 5%、β=60..300、Vcc 波动和
 * 通道校准误差的余量。区间刻意不追求“越窄越好”：窄区间会在实板上
 * 把正常件判成故障，宽区间则交给置信度和歧义合并处理。
 */
static const fault_template_t s_templates[] = {
    {FAULT_NONE,      1400.0f, 4000.0f, 1400.0f, 2800.0f,  35.0f,  52.0f,  5.0f, 13.0f, -0.2f, 0.8f, FD_NA_LOW, FD_NA_HIGH},
    {FAULT_R1_OPEN,  12000.0f,19000.0f, 1400.0f, 2800.0f, -70.0f, -25.0f, 20.0f, 90.0f, -5.0f, 5.0f, FD_NA_LOW, FD_NA_HIGH},
    {FAULT_R1_SHORT,     0.0f,   80.0f,    0.0f,   25.0f,-240.0f, -70.0f,-20.0f, 20.0f, -5.0f, 5.0f, FD_NA_LOW, FD_NA_HIGH},
    {FAULT_R2_OPEN,     10.0f,   70.0f,    5.0f,   60.0f,   8.0f,  24.0f,  5.0f, 30.0f, -5.0f, 5.0f, FD_NA_LOW, FD_NA_HIGH},
    {FAULT_R2_SHORT,     0.0f,   80.0f, 1400.0f, 2800.0f,-280.0f, -90.0f,-20.0f, 20.0f, -5.0f, 5.0f, FD_NA_LOW, FD_NA_HIGH},
    {FAULT_R3_OPEN,     40.0f,  500.0f,   20.0f,  500.0f, -70.0f,  -5.0f,-10.0f, 30.0f, -5.0f, 5.0f, FD_NA_LOW, FD_NA_HIGH},
    {FAULT_R3_SHORT,  1400.0f, 4000.0f,    0.0f,   20.0f,-240.0f, -80.0f,-20.0f, 20.0f, -5.0f, 5.0f, FD_NA_LOW, FD_NA_HIGH},
    {FAULT_R4_OPEN,   8000.0f,13000.0f, 1400.0f, 2800.0f, -70.0f, -25.0f, 20.0f, 90.0f, -5.0f, 5.0f, FD_NA_LOW, FD_NA_HIGH},
    {FAULT_R4_SHORT,     5.0f,   70.0f,    5.0f,   60.0f,   8.0f,  24.0f,  5.0f, 30.0f, -5.0f, 5.0f, FD_NA_LOW, FD_NA_HIGH},
    {FAULT_C1_OPEN,  45000.0f,  1.0e15f, 1400.0f, 2800.0f,-200.0f, -30.0f, 10.0f, 90.0f, -5.0f, 5.0f, FD_NA_LOW, FD_NA_HIGH},
    {FAULT_C2_OPEN,   5000.0f,16000.0f, 1400.0f, 2800.0f,   2.0f,   9.0f, -1.0f,  2.0f, -5.0f, 5.0f, FD_NA_LOW, FD_NA_HIGH},
    {FAULT_C2_DOUBLE, 1200.0f, 3500.0f, 1400.0f, 2800.0f,  35.0f,  52.0f,  2.0f,  6.5f, -5.0f, 5.0f, FD_NA_LOW, FD_NA_HIGH},
    {FAULT_C3_OPEN,   1400.0f, 4000.0f, 1400.0f, 2800.0f,  35.0f,  52.0f,  5.0f, 13.0f, -0.6f, 0.05f, FD_NA_LOW, FD_NA_HIGH},
    {FAULT_C3_DOUBLE, 1400.0f, 4000.0f, 1400.0f, 2800.0f,  35.0f,  52.0f,  5.0f, 13.0f,  0.8f, 3.0f, 50000.0f, 100000.0f},
};

static const char *const s_codes[] = {
    "NONE", "R1_OPEN", "R1_SHORT", "R2_OPEN", "R2_SHORT", "R3_OPEN",
    "R3_SHORT", "R4_OPEN", "R4_SHORT", "C1_OPEN", "C2_OPEN", "C2_DOUBLE",
    "C3_OPEN", "C3_DOUBLE", "R2O_R4S", "UNKNOWN",
};

static const char *const s_labels[] = {
    "NO FAULT", "R1 OPEN", "R1 SHORT", "R2 OPEN", "R2 SHORT", "R3 OPEN",
    "R3 SHORT", "R4 OPEN", "R4 SHORT", "C1 OPEN", "C2 OPEN", "C2 X2",
    "C3 OPEN", "C3 X2", "R2OPEN/R4SHORT", "UNCERTAIN",
};

static const char *const s_labels_zh[] = {
    "未检出故障", "R1 开路", "R1 短路", "R2 开路", "R2 短路", "R3 开路",
    "R3 短路", "R4 开路", "R4 短路", "C1 开路", "C2 开路", "C2 容量翻倍",
    "C3 开路", "C3 容量翻倍", "R2 开路/R4 短路", "证据不足",
};

static bool finite_positive(float value)
{
    return isfinite(value) && (value > 0.0f);
}

/** @brief 在升序频点上按 log10(f) 线性插值；越界取端点。 */
static bool gain_at(const fault_diag_point_t *points, uint32_t count,
                    float freq_hz, float *out)
{
    if ((points == NULL) || (count == 0u) || (out == NULL) ||
        !finite_positive(freq_hz)) {
        return false;
    }
    if (count == 1u) {
        if (!isfinite(points[0].gain_db)) {
            return false;
        }
        *out = points[0].gain_db;
        return true;
    }
    if (freq_hz <= (float)points[0].freq_hz) {
        if (!isfinite(points[0].gain_db)) {
            return false;
        }
        *out = points[0].gain_db;
        return true;
    }
    const uint32_t last = count - 1u;
    if (freq_hz >= (float)points[last].freq_hz) {
        if (!isfinite(points[last].gain_db)) {
            return false;
        }
        *out = points[last].gain_db;
        return true;
    }

    for (uint32_t i = 1u; i < count; i++) {
        const float f0 = (float)points[i - 1u].freq_hz;
        const float f1 = (float)points[i].freq_hz;
        if ((f1 <= f0) || (freq_hz > f1)) {
            continue;
        }
        if (!isfinite(points[i - 1u].gain_db) ||
            !isfinite(points[i].gain_db)) {
            return false;
        }
        const float t = log10f(freq_hz / f0) / log10f(f1 / f0);
        *out = points[i - 1u].gain_db +
               t * (points[i].gain_db - points[i - 1u].gain_db);
        return isfinite(*out);
    }
    return false;
}

/** @brief 低端 -3 dB 交叉：从阈值以下首次回到阈值以上。 */
static float low_cutoff_hz(const fault_diag_point_t *points, uint32_t count,
                           float threshold_db)
{
    if ((points == NULL) || (count < 2u) || !isfinite(threshold_db)) {
        return 0.0f;
    }
    for (uint32_t i = 1u; i < count; i++) {
        const float g0 = points[i - 1u].gain_db;
        const float g1 = points[i].gain_db;
        if (!isfinite(g0) || !isfinite(g1)) {
            continue;
        }
        if ((g0 < threshold_db) && (g1 >= threshold_db)) {
            const float f0 = (float)points[i - 1u].freq_hz;
            const float f1 = (float)points[i].freq_hz;
            if ((f0 <= 0.0f) || (f1 <= f0) || (g0 == g1)) {
                return f1;
            }
            const float t = (threshold_db - g0) / (g1 - g0);
            const float value =
                powf(10.0f, log10f(f0) + t * (log10f(f1) - log10f(f0)));
            return isfinite(value) ? value : 0.0f;
        }
    }
    return 0.0f;
}

/** @brief 高端 -3 dB 交叉：从阈值以上首次跌到阈值以下。 */
static float high_cutoff_hz(const fault_diag_point_t *points, uint32_t count,
                            float threshold_db)
{
    if ((points == NULL) || (count < 2u) || !isfinite(threshold_db)) {
        return 0.0f;
    }
    for (uint32_t i = 1u; i < count; i++) {
        const float g0 = points[i - 1u].gain_db;
        const float g1 = points[i].gain_db;
        if (!isfinite(g0) || !isfinite(g1)) {
            continue;
        }
        if ((g0 >= threshold_db) && (g1 < threshold_db)) {
            const float f0 = (float)points[i - 1u].freq_hz;
            const float f1 = (float)points[i].freq_hz;
            if ((f0 <= 0.0f) || (f1 <= f0) || (g0 == g1)) {
                return f1;
            }
            const float t = (threshold_db - g0) / (g1 - g0);
            const float value =
                powf(10.0f, log10f(f0) + t * (log10f(f1) - log10f(f0)));
            return isfinite(value) ? value : 0.0f;
        }
    }
    return 0.0f;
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

    float mid = -FLT_MAX;
    float low = 0.0f;
    bool have_low = false;
    for (uint32_t i = 0u; i < count; i++) {
        if (!isfinite(points[i].gain_db)) {
            continue;
        }
        if (points[i].gain_db > mid) {
            mid = points[i].gain_db;
        }
        if (!have_low) {
            low = points[i].gain_db;
            have_low = true;
        }
    }
    if (!isfinite(mid) || !have_low) {
        *features = out;
        return false;
    }

    const float f_min = (float)points[0].freq_hz;
    const float f_max = (float)points[count - 1u].freq_hz;
    float ref = 0.0f;
    float high = 0.0f;
    float mid_ref = 0.0f;
    const bool have_ref = gain_at(points, count, 1000.0f, &ref);
    const bool have_mid_ref = gain_at(points, count, 3000.0f, &mid_ref);
    const float high_probe = (f_max < 50000.0f) ? f_max : 50000.0f;
    const bool have_high = gain_at(points, count, high_probe, &high);

    out.gain_mid_db = mid;
    out.gain_low_db = low;
    out.gain_ref_db = have_ref ? ref : low;
    out.gain_high_db = have_high ? high : out.gain_ref_db;
    out.low_shape_db = mid - low;
    out.hf_droop_db = (have_mid_ref ? mid_ref : out.gain_ref_db) -
                      out.gain_high_db;
    out.f_low_hz = low_cutoff_hz(points, count, mid - 3.0f);
    out.f_high_hz = high_cutoff_hz(points, count, mid - 3.0f);
    out.valid_mask |= FAULT_VALID_GAIN;
    if ((f_min <= 150.0f) && (f_max >= 1000.0f)) {
        out.valid_mask |= FAULT_VALID_LOW;
    }
    if (f_max >= 20000.0f) {
        out.valid_mask |= FAULT_VALID_HIGH;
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

bool fault_diag_classify(const fault_diag_features_t *features,
                         const fault_diag_features_t *baseline,
                         fault_diag_result_t *result)
{
    if ((features == NULL) || (result == NULL) ||
        ((features->valid_mask & (FAULT_VALID_RIN | FAULT_VALID_ROUT |
                                  FAULT_VALID_GAIN)) == 0u)) {
        return false;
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

    result->features = *features;
    result->flags = 0u;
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
     * R2 开路与 R4 短路：两者都让 9013 进入饱和，端口上 Rin≈25..31 Ω、
     * Rout≈16..26 Ω、增益≈16 dB，模板几乎重合。分差小于 12 个百分点时
     * 返回合并码，避免随机站队。
     */
    if (same_pair(best_code, second_code, FAULT_R2_OPEN, FAULT_R4_SHORT) &&
        ((best - second) < 12.0f)) {
        result->code = FAULT_R2O_R4S;
        result->confidence = (uint8_t)(best + 0.5f);
        result->runner_up = (best_code == FAULT_R2_OPEN) ? FAULT_R4_SHORT
                                                         : FAULT_R2_OPEN;
        result->runner_up_confidence = (uint8_t)(second + 0.5f);
        result->flags |= FAULT_FLAG_AMBIGUOUS;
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
