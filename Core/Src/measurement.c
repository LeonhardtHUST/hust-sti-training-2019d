/**
 * @file    measurement.c
 * @brief   软件五扫频状态机：设频 -> 稳定 -> 采集 -> 分析 -> 存点 -> 报告。
 *
 * 全部在主循环内非阻塞推进。每个状态都有截止时间，单频点采集超时会进入
 * ERROR 并保留已完成的数据点。DDS 寄存器细节在 dds.c，采集在 acquisition.c，
 * 幅度/相位算法在 signal_analysis.c。
 */

#include <math.h>
#include <stddef.h>

#include "main.h"

#include "acquisition.h"
#include "dds.h"
#include "measurement.h"
#include "signal_analysis.h"
#include "sweep_math.h"

static measurement_state_t s_state;
static measurement_error_t s_error;
static measurement_point_t s_points[MEASUREMENT_MAX_POINTS];
static sweep_gain_point_t  s_gain_points[MEASUREMENT_MAX_POINTS];
static uint32_t s_count;
static uint32_t s_target_count;
static uint32_t s_index;
static uint32_t s_current_freq_hz;
static uint32_t s_state_deadline_ms;
static float    s_mid_gain_db;
static float    s_cutoff_hz;

static bool deadline_expired(uint32_t now_ms)
{
    return (int32_t)(now_ms - s_state_deadline_ms) >= 0;
}

static void enter_state(measurement_state_t state, uint32_t timeout_ms)
{
    s_state = state;
    s_state_deadline_ms = HAL_GetTick() + timeout_ms;
}

static void fail(measurement_error_t error)
{
    s_error = error;
    s_state = MEASUREMENT_ERROR;

    /* 出错时尽量让 DDS 停止输出、采集回到空闲；失败不再级联成新错误。 */
    if (dds_is_ready()) {
        (void)dds_set_amplitude(MEASUREMENT_DDS_CHANNEL, 0u);
    }
    acq_reset();
}

static void finish_sweep(void)
{
    if (s_count == 0u) {
        fail(MEASUREMENT_ERROR_SIGNAL);
        return;
    }

    float max_gain = SWEEP_INVALID_RESULT;
    for (uint32_t i = 0u; i < s_count; i++) {
        s_gain_points[i].freq_hz = s_points[i].freq_hz;
        s_gain_points[i].gain_db = s_points[i].gain_db;
        if (isfinite(s_points[i].gain_db) && (s_points[i].gain_db > max_gain)) {
            max_gain = s_points[i].gain_db;
        }
    }
    if (!isfinite(max_gain)) {
        fail(MEASUREMENT_ERROR_SIGNAL);
        return;
    }

    s_mid_gain_db = max_gain;
    s_cutoff_hz = sweep_cutoff_hz(s_gain_points, s_count, max_gain - 3.0f);
    s_state = MEASUREMENT_REPORT;
}

void measurement_init(void)
{
    s_state = MEASUREMENT_IDLE;
    s_error = MEASUREMENT_ERROR_NONE;
    s_count = 0u;
    s_target_count = 0u;
    s_index = 0u;
    s_current_freq_hz = 0u;
    s_state_deadline_ms = 0u;
    s_mid_gain_db = SWEEP_INVALID_RESULT;
    s_cutoff_hz = 0.0f;
}

bool measurement_start(void)
{
    if (measurement_is_active()) {
        return false;
    }
    if (!dds_is_ready()) {
        fail(MEASUREMENT_ERROR_DDS);
        return false;
    }

    const uint32_t target = sweep_point_count(MEASUREMENT_F_MIN_HZ,
                                              MEASUREMENT_F_MAX_HZ,
                                              MEASUREMENT_POINTS_PER_DECADE);
    if ((target < 2u) || (target > MEASUREMENT_MAX_POINTS)) {
        fail(MEASUREMENT_ERROR_RANGE);
        return false;
    }

    /* 清掉可能尚未取走的单次采集帧，保证扫频从干净状态开始。 */
    acq_reset();

    s_error = MEASUREMENT_ERROR_NONE;
    s_count = 0u;
    s_index = 0u;
    s_target_count = target;
    s_current_freq_hz = 0u;
    s_mid_gain_db = SWEEP_INVALID_RESULT;
    s_cutoff_hz = 0.0f;

    if (!dds_set_amplitude(MEASUREMENT_DDS_CHANNEL, MEASUREMENT_DDS_ASF)) {
        fail(MEASUREMENT_ERROR_DDS);
        return false;
    }

    enter_state(MEASUREMENT_SET_FREQ, 0u);
    return true;
}

void measurement_abort(void)
{
    if (dds_is_ready()) {
        (void)dds_set_amplitude(MEASUREMENT_DDS_CHANNEL, 0u);
    }
    acq_reset();
    s_state = MEASUREMENT_IDLE;
}

void measurement_ack(void)
{
    if ((s_state == MEASUREMENT_REPORT) || (s_state == MEASUREMENT_ERROR)) {
        s_state = MEASUREMENT_IDLE;
    }
}

void measurement_poll(void)
{
    const uint32_t now_ms = HAL_GetTick();

    switch (s_state) {
    case MEASUREMENT_SET_FREQ:
        s_current_freq_hz = sweep_frequency_at(MEASUREMENT_F_MIN_HZ,
                                               MEASUREMENT_F_MAX_HZ,
                                               s_target_count, s_index);
        if (s_current_freq_hz == 0u) {
            fail(MEASUREMENT_ERROR_RANGE);
            break;
        }
        if (!dds_set_frequency(MEASUREMENT_DDS_CHANNEL, s_current_freq_hz)) {
            fail(MEASUREMENT_ERROR_DDS);
            break;
        }
        enter_state(MEASUREMENT_SETTLE, MEASUREMENT_SETTLE_MS);
        break;

    case MEASUREMENT_SETTLE:
        if (!deadline_expired(now_ms)) {
            break;
        }
        switch (acq_start()) {
        case ACQ_OK:
            enter_state(MEASUREMENT_ACQUIRE, MEASUREMENT_ACQUIRE_TIMEOUT_MS);
            break;
        case ACQ_BUSY:
            /* 上一帧还没取走；短暂等待后重试。 */
            enter_state(MEASUREMENT_SETTLE, 1u);
            break;
        case ACQ_ERROR:
        default:
            fail(MEASUREMENT_ERROR_ACQ);
            break;
        }
        break;

    case MEASUREMENT_ACQUIRE:
        if (acq_is_done()) {
            acq_frame_t frame;
            if (acq_get_frame(&frame) != ACQ_OK) {
                fail(MEASUREMENT_ERROR_ACQ);
                break;
            }

            sa_result_t result;
            sa_channels_analyse(&frame, &result);
            const float input_vpp = result.channel[0].vpp;
            const float output_vpp = result.channel[1].vpp;
            if (!isfinite(input_vpp) || (input_vpp <= 0.0f) ||
                !isfinite(output_vpp) || (output_vpp < 0.0f)) {
                fail(MEASUREMENT_ERROR_SIGNAL);
                break;
            }

            const float gain_db = sweep_gain_db(input_vpp, output_vpp);
            if (!isfinite(gain_db) || (gain_db == SWEEP_INVALID_RESULT)) {
                fail(MEASUREMENT_ERROR_SIGNAL);
                break;
            }

            measurement_point_t *point = &s_points[s_count];
            point->freq_hz = s_current_freq_hz;
            point->input_vpp = input_vpp;
            point->output_vpp = output_vpp;
            point->gain_db = gain_db;
            point->phase_deg = result.phase_deg;
            s_count++;
            s_index++;

            if (s_index >= s_target_count) {
                finish_sweep();
            } else {
                enter_state(MEASUREMENT_SET_FREQ, 0u);
            }
        } else if (deadline_expired(now_ms)) {
            fail(MEASUREMENT_ERROR_TIMEOUT);
        }
        break;

    case MEASUREMENT_IDLE:
    case MEASUREMENT_ANALYZE:
    case MEASUREMENT_STORE:
    case MEASUREMENT_REPORT:
    case MEASUREMENT_ERROR:
    default:
        break;
    }
}

measurement_state_t measurement_state(void)
{
    return s_state;
}

measurement_error_t measurement_error(void)
{
    return s_error;
}

uint32_t measurement_point_count(void)
{
    return s_count;
}

uint32_t measurement_target_count(void)
{
    return s_target_count;
}

uint32_t measurement_current_freq_hz(void)
{
    return s_current_freq_hz;
}

float measurement_mid_gain_db(void)
{
    return s_mid_gain_db;
}

float measurement_cutoff_hz(void)
{
    return s_cutoff_hz;
}

const measurement_point_t *measurement_points(void)
{
    if (s_count == 0u) {
        return NULL;
    }
    return s_points;
}

bool measurement_is_active(void)
{
    return (s_state != MEASUREMENT_IDLE) &&
           (s_state != MEASUREMENT_REPORT) &&
           (s_state != MEASUREMENT_ERROR);
}
