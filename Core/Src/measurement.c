/**
 * @file    measurement.c
 * @brief   软件五测量状态机：设频 -> 稳定 -> 采集 -> 分析 -> 存点 / 算电阻 -> 报告。
 *
 * 全部在主循环内非阻塞推进。每个状态都有截止时间，单频点采集超时会进入
 * ERROR 并保留已完成的结果。DDS 寄存器细节在 dds.c，采集在 acquisition.c，
 * 单音拟合在 tone_fit.c，三板切换在 board_control.c。
 */

#include <math.h>
#include <stddef.h>

#include "main.h"

#include "acquisition.h"
#include "board_control.h"
#include "dds.h"
#include "measurement.h"
#include "signal_analysis.h"
#include "sweep_math.h"
#include "sample_plan.h"
#include "tone_fit.h"

/** @brief 默认扫频参数；measurement_init() 会恢复这组值。 */
static const measurement_sweep_config_t s_default_sweep_config = {
    .f_min_hz = MEASUREMENT_F_MIN_HZ,
    .f_max_hz = MEASUREMENT_F_MAX_HZ,
    .points = MEASUREMENT_DEFAULT_POINTS, /* 2 Hz–1 MHz，含 1 kHz */
    .settle_ms = MEASUREMENT_SETTLE_MS,
};

static measurement_state_t s_state;
static measurement_mode_t s_mode;
static measurement_error_t s_error;
static measurement_sweep_config_t s_sweep_config;
static measurement_sweep_config_t s_run_sweep_config;
static measurement_point_t s_points[MEASUREMENT_MAX_POINTS];
static sweep_gain_point_t  s_gain_points[MEASUREMENT_MAX_POINTS];
static uint32_t s_count;
static uint32_t s_target_count;
static uint32_t s_index;
static uint32_t s_step;
static uint32_t s_current_freq_hz;
static uint32_t s_state_deadline_ms;
static float    s_mid_gain_db;
static float    s_cutoff_hz;
static float    s_low_hz;
static uint32_t s_ticks;
static float    s_vin_open;
static float    s_vin_loaded;
static float    s_vout_open;
static float    s_vout_loaded;
static float    s_rin;
static float    s_rout;
/* USER CODE BEGIN DiagnosticRoutState */
static bool     s_rout_optional;
/* USER CODE END DiagnosticRoutState */
static bool     s_continuous;
static measurement_frame_fn s_capture_frame;

static bool deadline_expired(uint32_t now_ms)
{
    return (int32_t)(now_ms - s_state_deadline_ms) >= 0;
}

/** @brief 扫频参数是否落在固件允许的采集窗口内。 */
static bool sweep_config_valid(const measurement_sweep_config_t *config)
{
    if (config == NULL || config->f_min_hz < MEASUREMENT_SWEEP_F_MIN_HZ ||
        config->f_max_hz > MEASUREMENT_SWEEP_F_MAX_HZ ||
        config->f_min_hz >= config->f_max_hz ||
        config->points < MEASUREMENT_SWEEP_POINTS_MIN ||
        config->points > MEASUREMENT_MAX_POINTS ||
        config->points > config->f_max_hz - config->f_min_hz + 1u ||
        config->settle_ms < MEASUREMENT_SWEEP_SETTLE_MIN_MS ||
        config->settle_ms > MEASUREMENT_SWEEP_SETTLE_MAX_MS) {
        return false;
    }
    uint32_t duration = config->points *
        (config->settle_ms + MEASUREMENT_SWEEP_POINT_OVERHEAD_MS);
    uint32_t f = 0u;
    for (uint32_t i = 0; i < config->points; ++i) {
        f = sweep_next_hz(config->f_min_hz, config->f_max_hz, config->points, i, f);
        duration += (2000u + f - 1u) / f;
    }
    return duration <= MEASUREMENT_SWEEP_MAX_MS;
}

static void enter_state(measurement_state_t state, uint32_t timeout_ms)
{
    s_state = state;
    s_state_deadline_ms = HAL_GetTick() + timeout_ms;
}

/* 电阻测量的两次幅度都必须为正且开路值大于带载值，否则比值没有物理意义。 */
static bool resistance_pair_valid(float open_vpp, float loaded_vpp)
{
    return isfinite(open_vpp) && isfinite(loaded_vpp) &&
           (open_vpp > 0.0f) && (loaded_vpp > 0.0f) &&
           (open_vpp > loaded_vpp);
}

static void fail(measurement_error_t error)
{
    s_capture_frame = NULL;
    s_error = error;
    s_state = MEASUREMENT_ERROR;
    /* 持续扫频遇到错误时停止循环，避免在错误状态下无限重试。 */
    s_continuous = false;

    /* 出错时尽量让 DDS 停止输出、采集回到空闲、三板回到默认直通； */
    /* 失败不再级联成新错误，已完成的结果保留。 */
    if (dds_is_ready()) {
        (void)dds_set_enabled_amplitude(0u);
    }
    acq_reset();
    board_control_set_fe_series(false);
    board_control_set_be_load(false);
}

static void finish_sweep(void)
{
    if (s_count == 0u) {
        fail(MEASUREMENT_ERROR_SIGNAL);
        return;
    }

    for (uint32_t i = 0u; i < s_count; i++) {
        s_gain_points[i].freq_hz = s_points[i].freq_hz;
        s_gain_points[i].gain_db = s_points[i].gain_db;
    }
    sweep_band_edges(s_gain_points, s_count, &s_mid_gain_db, &s_low_hz, &s_cutoff_hz);
    s_state = MEASUREMENT_REPORT;
}

void measurement_init(void)
{
    s_capture_frame = NULL;
    s_state = MEASUREMENT_IDLE;
    s_mode = MEASUREMENT_MODE_SWEEP;
    s_error = MEASUREMENT_ERROR_NONE;
    s_sweep_config = s_default_sweep_config;
    s_run_sweep_config = s_default_sweep_config;
    s_count = 0u;
    s_target_count = 0u;
    s_index = 0u;
    s_step = 0u;
    s_current_freq_hz = 0u;
    s_state_deadline_ms = 0u;
    s_mid_gain_db = SWEEP_INVALID_RESULT;
    s_low_hz = s_cutoff_hz = 0.0f;
    s_vin_open = 0.0f;
    s_vin_loaded = 0.0f;
    s_vout_open = 0.0f;
    s_vout_loaded = 0.0f;
    s_rin = 0.0f;
    s_rout = 0.0f;
    s_continuous = false;
}

bool measurement_set_sweep_config(const measurement_sweep_config_t *config)
{
    if (measurement_is_active() || !sweep_config_valid(config)) {
        return false;
    }

    s_sweep_config = *config;
    return true;
}

measurement_sweep_config_t measurement_sweep_config(void)
{
    return s_sweep_config;
}

measurement_sweep_config_t measurement_sweep_run_config(void)
{
    return s_run_sweep_config;
}

static bool start_mode(measurement_mode_t mode, bool continuous);

bool measurement_start(void)
{
    return measurement_start_mode(MEASUREMENT_MODE_SWEEP);
}

bool measurement_start_capture(measurement_frame_fn on_frame)
{
    if (!on_frame || !measurement_start_mode(MEASUREMENT_MODE_RIN)) {
        return false;
    }
    s_rout = 0.0f;
    s_capture_frame = on_frame;
    return true;
}

/* USER CODE BEGIN DiagnosticRoutStart */
bool measurement_start_diagnostic_rout(void)
{
    if (!measurement_start_mode(MEASUREMENT_MODE_ROUT)) {
        return false;
    }
    s_rout_optional = true;
    return true;
}
/* USER CODE END DiagnosticRoutStart */

bool measurement_start_loop(void)
{
    return start_mode(MEASUREMENT_MODE_SWEEP, true);
}

bool measurement_start_mode(measurement_mode_t mode)
{
    return start_mode(mode, false);
}

static bool start_mode(measurement_mode_t mode, bool continuous)
{
    s_continuous = false;
    if (measurement_is_active()) {
        return false;
    }
    if (!dds_is_ready()) {
        fail(MEASUREMENT_ERROR_DDS);
        return false;
    }

    uint32_t target = 0u;
    if (mode == MEASUREMENT_MODE_SWEEP) {
        if (!sweep_config_valid(&s_sweep_config)) {
            fail(MEASUREMENT_ERROR_RANGE);
            return false;
        }
        target = s_sweep_config.points;
    } else if (mode == MEASUREMENT_MODE_RIN) {
        if (!(MEASUREMENT_RIN_SERIES_OHM > 0.0f) ||
            (MEASUREMENT_RESISTANCE_FREQ_HZ == 0u)) {
            fail(MEASUREMENT_ERROR_RANGE);
            return false;
        }
    } else if (mode == MEASUREMENT_MODE_ROUT) {
        if (!(MEASUREMENT_ROUT_LOAD_OHM > 0.0f) ||
            (MEASUREMENT_RESISTANCE_FREQ_HZ == 0u)) {
            fail(MEASUREMENT_ERROR_RANGE);
            return false;
        }
    } else {
        fail(MEASUREMENT_ERROR_RANGE);
        return false;
    }

    /* 清掉可能尚未取走的单次采集帧，保证测量从干净状态开始。 */
    acq_reset();

    s_capture_frame = NULL;
    s_continuous = continuous && (mode == MEASUREMENT_MODE_SWEEP);
    s_error = MEASUREMENT_ERROR_NONE;
    /* USER CODE BEGIN DiagnosticRoutReset */
    s_rout_optional = false;
    /* USER CODE END DiagnosticRoutReset */
    s_mode = mode;
    s_count = 0u;
    s_index = 0u;
    s_step = 0u;
    s_current_freq_hz = 0u;
    s_mid_gain_db = SWEEP_INVALID_RESULT;
    s_low_hz = s_cutoff_hz = 0.0f;
    s_vin_open = 0.0f;
    s_vin_loaded = 0.0f;
    s_vout_open = 0.0f;
    s_vout_loaded = 0.0f;

    if (mode == MEASUREMENT_MODE_SWEEP) {
        s_run_sweep_config = s_sweep_config;
        s_target_count = target;
    } else {
        s_target_count = 0u;
        /* 只清本次要测的那一项，另一项的历史结果仍可通过 @STATUS 保留。 */
        if (mode == MEASUREMENT_MODE_RIN) {
            s_rin = 0.0f;
        } else {
            s_rout = 0.0f;
        }
        /* 电阻测量的第一次采集永远是“旁路 / 空载”，先明确切到默认态。 */
        board_control_set_fe_series(false);
        board_control_set_be_load(false);
    }

    if (!dds_set_enabled_amplitude(MEASUREMENT_DDS_ASF)) {
        fail(MEASUREMENT_ERROR_DDS);
        return false;
    }

    enter_state(MEASUREMENT_SET_FREQ, 0u);
    return true;
}

void measurement_abort(void)
{
    s_capture_frame = NULL;
    s_continuous = false;
    if (dds_is_ready()) {
        (void)dds_set_enabled_amplitude(0u);
    }
    acq_reset();
    board_control_set_fe_series(false);
    board_control_set_be_load(false);
    s_state = MEASUREMENT_IDLE;
}

void measurement_ack(void)
{
    /* 持续扫频：REPORT 被主循环消费后不关 DDS，清零本轮点数和派生量，
     * 直接回到 SET_FREQ 开始下一轮；停止由 measurement_abort() 完成。 */
    if ((s_state == MEASUREMENT_REPORT) && s_continuous &&
        (s_mode == MEASUREMENT_MODE_SWEEP)) {
        s_count = 0u;
        s_index = 0u;
        s_error = MEASUREMENT_ERROR_NONE;
        s_mid_gain_db = SWEEP_INVALID_RESULT;
        s_low_hz = s_cutoff_hz = 0.0f;
        enter_state(MEASUREMENT_SET_FREQ, 0u);
        return;
    }

    if ((s_state == MEASUREMENT_REPORT) || (s_state == MEASUREMENT_ERROR)) {
        s_continuous = false;
        if (dds_is_ready()) {
            (void)dds_set_enabled_amplitude(0u);
        }
        acq_reset();
        board_control_set_fe_series(false);
        board_control_set_be_load(false);
        s_state = MEASUREMENT_IDLE;
    }
}

void measurement_poll(void)
{
    const uint32_t now_ms = HAL_GetTick();

    switch (s_state) {
    case MEASUREMENT_SET_FREQ:
        if (s_mode == MEASUREMENT_MODE_SWEEP) {
            s_current_freq_hz = sweep_next_hz(s_run_sweep_config.f_min_hz,
                                                   s_run_sweep_config.f_max_hz,
                                                   s_target_count, s_index, s_current_freq_hz);
        } else {
            s_current_freq_hz = MEASUREMENT_RESISTANCE_FREQ_HZ;
        }
        if (s_current_freq_hz == 0u) {
            fail(MEASUREMENT_ERROR_RANGE);
            break;
        }
        if (!dds_set_enabled_frequency(s_current_freq_hz)) {
            fail(MEASUREMENT_ERROR_DDS);
            break;
        }
        enter_state(MEASUREMENT_SETTLE,
                    (s_mode == MEASUREMENT_MODE_SWEEP)
                        ? s_run_sweep_config.settle_ms
                        : MEASUREMENT_SETTLE_MS);
        break;

    case MEASUREMENT_SETTLE:
        if (!deadline_expired(now_ms)) {
            break;
        }
        s_ticks = sample_period_ticks(s_current_freq_hz);
        switch (acq_start_period(s_ticks)) {
        case ACQ_OK:
            enter_state(MEASUREMENT_ACQUIRE, MEASUREMENT_ACQUIRE_TIMEOUT_MS +
                        (2000u + s_current_freq_hz - 1u) / s_current_freq_hz);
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

            /* 即使贴轨也保留原始帧，便于定位 ADC 与前端异常。 */
            if (s_capture_frame != NULL) {
                s_capture_frame(&frame);
                s_capture_frame = NULL;
            }
            float codes1, codes2, phase;
            if (!tone_fit(frame.ch1, frame.ch2, frame.count, dds_programmed_hz(),
                          (float)SAMPLE_TIMER_HZ / (float)s_ticks, &codes1, &codes2, &phase)) {
                fail(MEASUREMENT_ERROR_SIGNAL);
                break;
            }
            const float ch1_raw = codes1 * SA_VOLTS_PER_COUNT;
            const float ch2_raw = codes2 * SA_VOLTS_PER_COUNT;

            if (s_mode == MEASUREMENT_MODE_SWEEP) {
                /* 扫频点上报 DUT 端电压：ADC 读数除以各自通道增益。 */
                const float input_vpp = ch1_raw / MEASUREMENT_CH1_ADC_GAIN;
                const float output_vpp = ch2_raw / MEASUREMENT_CH2_ADC_GAIN;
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
                point->phase_deg = phase;
                s_count++;
                s_index++;

                if (s_index >= s_target_count) {
                    finish_sweep();
                } else {
                    enter_state(MEASUREMENT_SET_FREQ, 0u);
                }
            } else if (s_mode == MEASUREMENT_MODE_RIN) {
                if (s_step == 0u) {
                    s_vin_open = ch1_raw;
                    board_control_set_fe_series(true);
                    s_step = 1u;
                    enter_state(MEASUREMENT_SETTLE, MEASUREMENT_SETTLE_MS);
                } else {
                    s_vin_loaded = ch1_raw;
                    if (!resistance_pair_valid(s_vin_open, s_vin_loaded)) {
                        fail(MEASUREMENT_ERROR_SIGNAL);
                        break;
                    }
                    const float rin = MEASUREMENT_RIN_SERIES_OHM * s_vin_loaded /
                                      (s_vin_open - s_vin_loaded);
                    if (!isfinite(rin) || (rin <= 0.0f)) {
                        fail(MEASUREMENT_ERROR_SIGNAL);
                        break;
                    }
                    s_rin = rin;
                    board_control_set_fe_series(false);
                    s_state = MEASUREMENT_REPORT;
                }
            } else if (s_mode == MEASUREMENT_MODE_ROUT) {
                if (s_step == 0u) {
                    s_vout_open = ch2_raw;
                    board_control_set_be_load(true);
                    s_step = 1u;
                    enter_state(MEASUREMENT_SETTLE, MEASUREMENT_SETTLE_MS);
                } else {
                    s_vout_loaded = ch2_raw;
                    /* USER CODE BEGIN DiagnosticRoutPair */
                    if (resistance_pair_valid(s_vout_open, s_vout_loaded)) {
                        const float rout = MEASUREMENT_ROUT_LOAD_OHM *
                                           (s_vout_open - s_vout_loaded) / s_vout_loaded;
                        if (!isfinite(rout) || (rout <= 0.0f)) {
                            fail(MEASUREMENT_ERROR_SIGNAL);
                            break;
                        }
                        s_rout = rout;
                    } else if (!s_rout_optional ||
                               !isfinite(s_vout_open) || !isfinite(s_vout_loaded)) {
                        fail(MEASUREMENT_ERROR_SIGNAL);
                        break;
                    }
                    /* 负载接入后幅度未下降或输出消失：诊断保留本轮的 0 占位。 */
                    /* USER CODE END DiagnosticRoutPair */
                    board_control_set_be_load(false);
                    s_state = MEASUREMENT_REPORT;
                }
            } else {
                fail(MEASUREMENT_ERROR_RANGE);
                break;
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

measurement_mode_t measurement_mode(void)
{
    return s_mode;
}

measurement_error_t measurement_error(void)
{
    return s_error;
}

uint32_t measurement_point_count(void)
{
    return (s_mode == MEASUREMENT_MODE_SWEEP) ? s_count : 0u;
}

uint32_t measurement_target_count(void)
{
    return (s_mode == MEASUREMENT_MODE_SWEEP) ? s_target_count : 0u;
}

uint32_t measurement_current_freq_hz(void)
{
    return s_current_freq_hz;
}

float measurement_mid_gain_db(void)
{
    return (s_mode == MEASUREMENT_MODE_SWEEP) ? s_mid_gain_db : SWEEP_INVALID_RESULT;
}

float measurement_cutoff_hz(void)
{
    return (s_mode == MEASUREMENT_MODE_SWEEP) ? s_cutoff_hz : 0.0f;
}

float measurement_input_resistance_ohm(void)
{
    return s_rin;
}

float measurement_output_resistance_ohm(void)
{
    return s_rout;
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

bool measurement_continuous(void)
{
    return s_continuous;
}

float measurement_low_cutoff_hz(void)
{
    return (s_mode == MEASUREMENT_MODE_SWEEP) ? s_low_hz : 0.0f;
}
