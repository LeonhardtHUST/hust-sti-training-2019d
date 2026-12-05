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

float sweep_cutoff_hz(const sweep_gain_point_t *points, uint32_t count,
                      float threshold_db)
{
    if ((points == NULL) || (count < 2u) || !isfinite(threshold_db)) {
        return SWEEP_INVALID_RESULT;
    }

    if (points[0].gain_db < threshold_db) {
        return (float)points[0].freq_hz;
    }

    for (uint32_t i = 1u; i < count; i++) {
        const float g0 = points[i - 1u].gain_db;
        const float g1 = points[i].gain_db;
        if (!isfinite(g0) || !isfinite(g1)) {
            continue;
        }
        if ((g0 >= threshold_db) && (g1 < threshold_db)) {
            const uint32_t f0 = points[i - 1u].freq_hz;
            const uint32_t f1 = points[i].freq_hz;
            if ((f0 == 0u) || (f1 == 0u) || (f1 <= f0) || (g0 == g1)) {
                return (float)f1;
            }

            const float t = (threshold_db - g0) / (g1 - g0);
            const float log_f = log10f((float)f0) +
                                t * (log10f((float)f1) - log10f((float)f0));
            const float value = powf(10.0f, log_f);
            if (!isfinite(value) || (value < 0.0f)) {
                return SWEEP_INVALID_RESULT;
            }
            return value;
        }
    }

    return 0.0f;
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
