/**
 * @file    sweep_math.c
 * @brief   软件五纯计算实现。
 */

#include <math.h>
#include <stddef.h>

#include "sweep_math.h"

uint32_t sweep_point_count(uint32_t f_min_hz, uint32_t f_max_hz,
                           uint32_t points_per_decade)
{
    if ((f_min_hz == 0u) || (f_max_hz <= f_min_hz) || (points_per_decade == 0u)) {
        return 0u;
    }

    const float decades = log10f((float)f_max_hz / (float)f_min_hz);
    const float raw_count = (float)points_per_decade * decades;
    if (!isfinite(raw_count) || (raw_count > 1000000.0f)) {
        return 0u;
    }

    uint32_t count = (uint32_t)floorf(raw_count + 0.0001f) + 1u;
    if (count < 2u) {
        count = 2u;
    }
    return count;
}

uint32_t sweep_frequency_at(uint32_t f_min_hz, uint32_t f_max_hz,
                            uint32_t count, uint32_t index)
{
    if ((f_min_hz == 0u) || (f_max_hz <= f_min_hz) || (count == 0u) ||
        (index >= count)) {
        return 0u;
    }
    if (count == 1u) {
        return f_min_hz;
    }
    if (index == 0u) {
        return f_min_hz;
    }
    if (index == (count - 1u)) {
        return f_max_hz;
    }

    const float ratio = (float)f_max_hz / (float)f_min_hz;
    const float exponent = (float)index / (float)(count - 1u);
    const float value = (float)f_min_hz * powf(ratio, exponent);
    if (!isfinite(value) || (value < 0.0f)) {
        return 0u;
    }

    const uint32_t rounded = (uint32_t)(value + 0.5f);
    if (rounded < f_min_hz) {
        return f_min_hz;
    }
    if (rounded > f_max_hz) {
        return f_max_hz;
    }
    return rounded;
}

uint32_t sweep_next_hz(uint32_t first, uint32_t last, uint32_t count,
                       uint32_t index, uint32_t previous)
{
    if (!first || first >= last || count < 2u || count - 1u > last - first ||
        index >= count) {
        return 0u;
    }
    if (index == 0u) {
        return first;
    }
    uint32_t upper = last - (count - 1u - index);
    if (count >= 3u && first < SWEEP_MID_HZ && last > SWEEP_MID_HZ) {
        const float position = logf((float)SWEEP_MID_HZ / first) /
                               logf((float)last / first);
        uint32_t k = (uint32_t)lroundf(position * (count - 1u));
        if (k == 0u) k = 1u;
        if (k >= count - 1u) k = count - 2u;
        if (k > SWEEP_MID_HZ - first) k = SWEEP_MID_HZ - first;
        if (count - 1u - k > last - SWEEP_MID_HZ) {
            k = count - 1u - (last - SWEEP_MID_HZ);
        }
        if (index == k) return SWEEP_MID_HZ;
        if (index < k) upper = SWEEP_MID_HZ - (k - index);
    }
    const uint32_t f = sweep_frequency_at(first, last, count, index);
    if (f <= previous) return previous + 1u;
    return f > upper ? upper : f;
}

float sweep_gain_db(float input_vpp, float output_vpp)
{
    if (!isfinite(input_vpp) || !isfinite(output_vpp) ||
        (input_vpp <= 0.0f) || (output_vpp < 0.0f)) {
        return SWEEP_INVALID_RESULT;
    }
    if (output_vpp == 0.0f) {
        return SWEEP_GAIN_FLOOR_DB;
    }

    const float gain = 20.0f * log10f(output_vpp / input_vpp);
    return isfinite(gain) ? gain : SWEEP_INVALID_RESULT;
}

float sweep_gain_at(const sweep_gain_point_t *points, uint32_t count, uint32_t freq_hz)
{
    if ((points == NULL) || (count == 0u) || (points[0].freq_hz == 0u) ||
        (freq_hz < points[0].freq_hz) || (freq_hz > points[count - 1u].freq_hz)) {
        return SWEEP_INVALID_RESULT;
    }

    float result = SWEEP_INVALID_RESULT;
    for (uint32_t i = 0u; i < count; i++) {
        const sweep_gain_point_t p = points[i];
        if (!isfinite(p.gain_db) || (p.gain_db == SWEEP_INVALID_RESULT) ||
            ((i > 0u) && (p.freq_hz < points[i - 1u].freq_hz))) {
            return SWEEP_INVALID_RESULT;
        }
        if (p.freq_hz == freq_hz) {
            result = p.gain_db;
        } else if ((i > 0u) && (points[i - 1u].freq_hz < freq_hz) &&
                   (freq_hz < p.freq_hz)) {
            const sweep_gain_point_t prev = points[i - 1u];
            const float t = logf((float)freq_hz / prev.freq_hz) /
                            logf((float)p.freq_hz / prev.freq_hz);
            result = prev.gain_db + t * (p.gain_db - prev.gain_db);
        }
    }
    return isfinite(result) ? result : SWEEP_INVALID_RESULT;
}

/* 从参考频率向外搜索。按升序遍历时，低端保留最后一个交点，高端取第一个。 */
static void find_edges(const sweep_gain_point_t *points, uint32_t count,
                       float threshold, float *low, float *high)
{
    for (uint32_t i = 1u; i < count; i++) {
        const sweep_gain_point_t a = points[i - 1u];
        const sweep_gain_point_t b = points[i];
        if (a.freq_hz == b.freq_hz) {
            continue;
        }
        if ((a.freq_hz < SWEEP_MID_HZ) && (a.gain_db <= threshold) &&
            (b.gain_db > threshold)) {
            const float t = (threshold - a.gain_db) / (b.gain_db - a.gain_db);
            *low = a.freq_hz * powf((float)b.freq_hz / a.freq_hz, t);
        } else if ((b.freq_hz > SWEEP_MID_HZ) && (b.gain_db <= threshold) &&
                   (a.gain_db > threshold)) {
            const float t = (threshold - b.gain_db) / (a.gain_db - b.gain_db);
            *high = b.freq_hz * powf((float)a.freq_hz / b.freq_hz, t);
            break;
        }
    }
}

void sweep_band_edges(const sweep_gain_point_t *points, uint32_t count,
                      float *mid_db, float *low_hz, float *high_hz)
{
    const float mid = sweep_gain_at(points, count, SWEEP_MID_HZ);
    float low = 0.0f;
    float high = 0.0f;
    if (mid != SWEEP_INVALID_RESULT) {
        find_edges(points, count, mid - 3.0f, &low, &high);
    }
    if (mid_db != NULL) {
        *mid_db = mid;
    }
    if (low_hz != NULL) {
        *low_hz = low;
    }
    if (high_hz != NULL) {
        *high_hz = high;
    }
}

float sweep_cutoff_hz(const sweep_gain_point_t *points, uint32_t count,
                      float threshold_db)
{
    const float mid = sweep_gain_at(points, count, SWEEP_MID_HZ);
    if ((count < 2u) || !isfinite(threshold_db) || (mid == SWEEP_INVALID_RESULT)) {
        return SWEEP_INVALID_RESULT;
    }
    float low = 0.0f;
    float high = 0.0f;
    if (mid > threshold_db) {
        find_edges(points, count, threshold_db, &low, &high);
    }
    return high;
}

float sweep_input_resistance_ohm(float source_vpp, float input_vpp,
                                 float series_resistor_ohm)
{
    if (!isfinite(source_vpp) || !isfinite(input_vpp) ||
        !isfinite(series_resistor_ohm) || (source_vpp <= 0.0f) ||
        (input_vpp <= 0.0f) || (series_resistor_ohm <= 0.0f) ||
        (source_vpp <= input_vpp)) {
        return SWEEP_INVALID_RESULT;
    }

    const float resistance = series_resistor_ohm * input_vpp / (source_vpp - input_vpp);
    return isfinite(resistance) ? resistance : SWEEP_INVALID_RESULT;
}

float sweep_output_resistance_ohm(float open_vpp, float loaded_vpp,
                                  float load_resistor_ohm)
{
    if (!isfinite(open_vpp) || !isfinite(loaded_vpp) ||
        !isfinite(load_resistor_ohm) || (open_vpp <= 0.0f) ||
        (loaded_vpp <= 0.0f) || (load_resistor_ohm <= 0.0f)) {
        return SWEEP_INVALID_RESULT;
    }

    const float resistance = load_resistor_ohm * (open_vpp - loaded_vpp) / loaded_vpp;
    return isfinite(resistance) ? resistance : SWEEP_INVALID_RESULT;
}
