/**
 * @file    test_measurement_state.c
 * @brief   measurement.c 的主机回归（L2）：用 Mock DDS / 采集 / 分析 / 三板控制
 *          验证扫频、电阻测量与错误状态机。
 *
 * 编译时把 tests/host/stub 放在 include 最前面，替换 main.h，从而不依赖 HAL：
 *   gcc -std=c11 -Wall -Wextra -Werror \
 *       -I tests/host/stub -I Core/Inc -I app/inc \
 *       tests/host/test_measurement_state.c Core/Src/measurement.c \
 *       app/src/sweep_math.c -lm -o measurement_test
 *
 * board_control.c 依赖 HAL，这里用本文件内的 stub 代替，只记录逻辑状态。
 */

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "acquisition.h"
#include "board_control.h"
#include "measurement.h"
#include "signal_analysis.h"
#include "sweep_math.h"

/* ---- 三板控制 stub：记录 FE 串入 / BE 负载状态 ---- */
static bool s_fe_series;
static bool s_be_load;

void board_control_init(void)
{
    s_fe_series = false;
    s_be_load = false;
}

void board_control_set_fe_series(bool inserted)
{
    s_fe_series = inserted;
}

void board_control_set_be_load(bool connected)
{
    s_be_load = connected;
}

bool board_control_fe_series(void)
{
    return s_fe_series;
}

bool board_control_be_load(void)
{
    return s_be_load;
}

/* ---- DDS / 采集 / 分析 stub ---- */
static uint32_t s_tick_ms;
static bool s_dds_ready = true;
static bool s_never_done;
static bool s_acq_running;
static uint32_t s_done_at_ms;
static uint16_t s_ch1[ACQ_SAMPLES_PER_CHANNEL];
static uint16_t s_ch2[ACQ_SAMPLES_PER_CHANNEL];
static float s_input_vpp = 42.67f;
static float s_output_vpp = 2.5f;
static float s_rin_open_vpp = 0.2187364f;
static float s_rin_loaded_vpp = 0.03742446f;
static float s_rout_open_vpp = 0.2011821f;
static float s_rout_loaded_vpp = 0.05269559f;
static bool s_acquire_saw_fe_series;
static bool s_acquire_saw_be_load;
static int s_failures;

uint32_t HAL_GetTick(void)
{
    return s_tick_ms;
}

bool dds_is_ready(void)
{
    return s_dds_ready;
}

bool dds_set_frequency(uint8_t channel, uint32_t freq_hz)
{
    (void)channel;
    return (freq_hz > 0u) && s_dds_ready;
}

bool dds_set_amplitude(uint8_t channel, uint16_t asf)
{
    (void)channel;
    (void)asf;
    return s_dds_ready;
}

void acq_reset(void)
{
    s_acq_running = false;
}

acq_status_t acq_start(void)
{
    s_acq_running = true;
    s_done_at_ms = s_tick_ms + 5u;
    return ACQ_OK;
}

bool acq_is_done(void)
{
    return s_acq_running && !s_never_done && (s_tick_ms >= s_done_at_ms);
}

acq_status_t acq_get_frame(acq_frame_t *frame)
{
    if (frame == NULL) {
        return ACQ_ERROR;
    }
    if (!acq_is_done()) {
        return ACQ_BUSY;
    }

    frame->ch1 = s_ch1;
    frame->ch2 = s_ch2;
    frame->count = ACQ_SAMPLES_PER_CHANNEL;
    s_acq_running = false;
    return ACQ_OK;
}

void sa_channels_analyse(const acq_frame_t *frame, sa_result_t *result)
{
    (void)frame;
    if (result == NULL) {
        return;
    }

    if (s_fe_series) {
        s_acquire_saw_fe_series = true;
    }
    if (s_be_load) {
        s_acquire_saw_be_load = true;
    }

    float ch1_vpp = s_input_vpp;
    float ch2_vpp = s_output_vpp;

    switch (measurement_mode()) {
    case MEASUREMENT_MODE_RIN:
        ch1_vpp = s_fe_series ? s_rin_loaded_vpp : s_rin_open_vpp;
        ch2_vpp = 1.0f;
        break;
    case MEASUREMENT_MODE_ROUT:
        ch1_vpp = 1.0f;
        ch2_vpp = s_be_load ? s_rout_loaded_vpp : s_rout_open_vpp;
        break;
    case MEASUREMENT_MODE_SWEEP:
    default:
        break;
    }

    result->channel[0].vpp = ch1_vpp;
    result->channel[0].dc_offset = 1.65f;
    result->channel[1].vpp = ch2_vpp;
    result->channel[1].dc_offset = 1.65f;
    result->phase_deg = 0.0f;
}

static void expect_true(const char *label, bool condition)
{
    if (!condition) {
        printf("FAIL %s\n", label);
        s_failures++;
    } else {
        printf("ok   %s\n", label);
    }
}

static bool poll_until_report(uint32_t max_steps)
{
    for (uint32_t i = 0u; i < max_steps; i++) {
        s_tick_ms += 10u;
        measurement_poll();
        if (measurement_state() == MEASUREMENT_REPORT) {
            return true;
        }
        if (measurement_state() == MEASUREMENT_ERROR) {
            return false;
        }
    }
    return false;
}

static bool poll_until_error(uint32_t max_steps)
{
    for (uint32_t i = 0u; i < max_steps; i++) {
        s_tick_ms += 10u;
        measurement_poll();
        if (measurement_state() == MEASUREMENT_ERROR) {
            return true;
        }
        if (measurement_state() == MEASUREMENT_REPORT) {
            return false;
        }
    }
    return false;
}

static void reset_fixture(void)
{
    s_tick_ms = 0u;
    s_dds_ready = true;
    s_never_done = false;
    s_acq_running = false;
    s_done_at_ms = 0u;
    s_input_vpp = 42.67f;  /* 42.67 / 42.67 = 1.0 V DUT 输入 */
    s_output_vpp = 2.5f;   /* 2.5 / 0.25 = 10.0 V DUT 输出 -> 20 dB */
    s_rin_open_vpp = 0.2187364f;
    s_rin_loaded_vpp = 0.03742446f;
    s_rout_open_vpp = 0.2011821f;
    s_rout_loaded_vpp = 0.05269559f;
    s_fe_series = false;
    s_be_load = false;
    s_acquire_saw_fe_series = false;
    s_acquire_saw_be_load = false;
    measurement_init();
}

static void test_full_sweep(void)
{
    reset_fixture();
    expect_true("start full sweep", measurement_start());
    expect_true("mode is SWEEP", measurement_mode() == MEASUREMENT_MODE_SWEEP);
    expect_true("target is 61 points", measurement_target_count() == 61u);
    expect_true("state active after start", measurement_is_active());
    expect_true("sweep reaches REPORT", poll_until_report(1000u));
    expect_true("state is REPORT", measurement_state() == MEASUREMENT_REPORT);
    expect_true("all 61 points stored", measurement_point_count() == 61u);
    expect_true("first point 100 Hz",
                measurement_points()[0].freq_hz == 100u);
    expect_true("last point 100 kHz",
                measurement_points()[60].freq_hz == 100000u);
    expect_true("channel gain removed from input Vpp",
                fabsf(measurement_points()[0].input_vpp - 1.0f) < 1.0e-4f);
    expect_true("channel gain removed from output Vpp",
                fabsf(measurement_points()[0].output_vpp - 10.0f) < 1.0e-4f);
    expect_true("constant 20 dB gain",
                (measurement_points()[0].gain_db > 19.99f) &&
                (measurement_points()[0].gain_db < 20.01f));
    expect_true("mid gain is 20 dB",
                (measurement_mid_gain_db() > 19.99f) &&
                (measurement_mid_gain_db() < 20.01f));
    expect_true("no cutoff crossing", measurement_cutoff_hz() == 0.0f);

    measurement_ack();
    expect_true("ack returns IDLE", measurement_state() == MEASUREMENT_IDLE);
    expect_true("points survive ack", measurement_point_count() == 61u);
}

static void test_abort(void)
{
    reset_fixture();
    expect_true("start abort case", measurement_start());
    for (uint32_t i = 0u; i < 5u; i++) {
        s_tick_ms += 10u;
        measurement_poll();
    }
    measurement_abort();
    expect_true("abort returns IDLE", measurement_state() == MEASUREMENT_IDLE);
    expect_true("abort stops activity", !measurement_is_active());
    expect_true("abort leaves FE bypass", !board_control_fe_series());
    expect_true("abort leaves BE open", !board_control_be_load());
}

static void test_dds_not_ready(void)
{
    reset_fixture();
    s_dds_ready = false;
    expect_true("start rejects missing DDS", !measurement_start());
    expect_true("missing DDS sets ERROR",
                measurement_state() == MEASUREMENT_ERROR);
    expect_true("missing DDS error code",
                measurement_error() == MEASUREMENT_ERROR_DDS);
    measurement_ack();
}

static void test_acquire_timeout(void)
{
    reset_fixture();
    s_never_done = true;
    expect_true("start timeout case", measurement_start());
    expect_true("acquire timeout reaches ERROR", poll_until_error(100u));
    expect_true("timeout error code",
                measurement_error() == MEASUREMENT_ERROR_TIMEOUT);
    measurement_ack();
}

static void test_signal_missing(void)
{
    reset_fixture();
    s_input_vpp = 0.0f;
    expect_true("start missing-signal case", measurement_start());
    expect_true("missing signal reaches ERROR", poll_until_error(100u));
    expect_true("signal error code",
                measurement_error() == MEASUREMENT_ERROR_SIGNAL);
    measurement_ack();
}

static void test_input_resistance(void)
{
    reset_fixture();
    expect_true("start RIN", measurement_start_mode(MEASUREMENT_MODE_RIN));
    expect_true("mode is RIN", measurement_mode() == MEASUREMENT_MODE_RIN);
    expect_true("RIN target is 0", measurement_target_count() == 0u);
    expect_true("RIN point count is 0", measurement_point_count() == 0u);
    expect_true("RIN has no point array", measurement_points() == NULL);
    expect_true("RIN starts with FE bypass", !board_control_fe_series());
    expect_true("RIN starts with BE open", !board_control_be_load());
    expect_true("RIN reaches REPORT", poll_until_report(100u));
    expect_true("RIN is about 2064 ohm",
                fabsf(measurement_input_resistance_ohm() - 2064.0f) < 1.0f);
    expect_true("RIN leaves ROUT unset",
                measurement_output_resistance_ohm() == 0.0f);
    expect_true("FE series was applied during RIN", s_acquire_saw_fe_series);
    expect_true("FE returns to bypass after RIN", !board_control_fe_series());
    expect_true("BE stays open during RIN", !board_control_be_load());
    expect_true("RIN mid gain is invalid",
                measurement_mid_gain_db() == SWEEP_INVALID_RESULT);
    expect_true("RIN cutoff is 0", measurement_cutoff_hz() == 0.0f);

    measurement_ack();
    expect_true("RIN ack returns IDLE", measurement_state() == MEASUREMENT_IDLE);
    expect_true("RIN result survives ack",
                fabsf(measurement_input_resistance_ohm() - 2064.0f) < 1.0f);
}

static void test_output_resistance(void)
{
    reset_fixture();
    expect_true("start ROUT", measurement_start_mode(MEASUREMENT_MODE_ROUT));
    expect_true("mode is ROUT", measurement_mode() == MEASUREMENT_MODE_ROUT);
    expect_true("ROUT target is 0", measurement_target_count() == 0u);
    expect_true("ROUT point count is 0", measurement_point_count() == 0u);
    expect_true("ROUT starts with FE bypass", !board_control_fe_series());
    expect_true("ROUT starts with BE open", !board_control_be_load());
    expect_true("ROUT reaches REPORT", poll_until_report(100u));
    expect_true("ROUT is about 2818 ohm",
                fabsf(measurement_output_resistance_ohm() - 2818.0f) < 1.0f);
    expect_true("ROUT leaves RIN unset",
                measurement_input_resistance_ohm() == 0.0f);
    expect_true("BE load was applied during ROUT", s_acquire_saw_be_load);
    expect_true("BE returns to open after ROUT", !board_control_be_load());
    expect_true("FE stays bypassed during ROUT", !board_control_fe_series());
    expect_true("ROUT mid gain is invalid",
                measurement_mid_gain_db() == SWEEP_INVALID_RESULT);
    expect_true("ROUT cutoff is 0", measurement_cutoff_hz() == 0.0f);

    measurement_ack();
    expect_true("ROUT ack returns IDLE", measurement_state() == MEASUREMENT_IDLE);
    expect_true("ROUT result survives ack",
                fabsf(measurement_output_resistance_ohm() - 2818.0f) < 1.0f);
}

static void test_resistance_results_are_independent(void)
{
    reset_fixture();
    expect_true("prepare RIN", measurement_start_mode(MEASUREMENT_MODE_RIN));
    expect_true("prepare RIN report", poll_until_report(100u));
    measurement_ack();

    const float rin_before = measurement_input_resistance_ohm();
    expect_true("ROUT start keeps RIN",
                measurement_start_mode(MEASUREMENT_MODE_ROUT));
    expect_true("RIN survives ROUT start",
                fabsf(measurement_input_resistance_ohm() - rin_before) < 1.0e-6f);
    expect_true("ROUT reaches report after RIN", poll_until_report(100u));
    expect_true("both resistances valid after ROUT",
                (measurement_input_resistance_ohm() > 2000.0f) &&
                (measurement_output_resistance_ohm() > 2800.0f));
    measurement_ack();
}

static void test_resistance_invalid(void)
{
    reset_fixture();
    /* 带载幅度不小于开路幅度，比值没有物理意义，应报 SIGNAL。 */
    s_rin_loaded_vpp = s_rin_open_vpp;
    expect_true("start invalid RIN", measurement_start_mode(MEASUREMENT_MODE_RIN));
    expect_true("invalid RIN reaches ERROR", poll_until_error(100u));
    expect_true("invalid RIN error code",
                measurement_error() == MEASUREMENT_ERROR_SIGNAL);
    expect_true("invalid RIN leaves FE bypass", !board_control_fe_series());
    expect_true("invalid RIN leaves BE open", !board_control_be_load());
    expect_true("invalid RIN keeps result at 0",
                measurement_input_resistance_ohm() == 0.0f);
    measurement_ack();

    reset_fixture();
    s_rout_loaded_vpp = 0.0f;
    expect_true("start invalid ROUT", measurement_start_mode(MEASUREMENT_MODE_ROUT));
    expect_true("invalid ROUT reaches ERROR", poll_until_error(100u));
    expect_true("invalid ROUT error code",
                measurement_error() == MEASUREMENT_ERROR_SIGNAL);
    expect_true("invalid ROUT leaves BE open", !board_control_be_load());
    expect_true("invalid ROUT leaves FE bypass", !board_control_fe_series());
    measurement_ack();
}

static void test_resistance_abort_resets_board(void)
{
    reset_fixture();
    expect_true("start RIN for abort", measurement_start_mode(MEASUREMENT_MODE_RIN));

    bool saw_series = false;
    for (uint32_t i = 0u; (i < 100u) && !saw_series; i++) {
        s_tick_ms += 10u;
        measurement_poll();
        saw_series = board_control_fe_series();
    }
    expect_true("RIN abort test reached series step", saw_series);

    measurement_abort();
    expect_true("abort leaves FE bypass", !board_control_fe_series());
    expect_true("abort leaves BE open", !board_control_be_load());
    expect_true("abort returns IDLE", measurement_state() == MEASUREMENT_IDLE);
}

int main(void)
{
    test_full_sweep();
    test_abort();
    test_dds_not_ready();
    test_acquire_timeout();
    test_signal_missing();
    test_input_resistance();
    test_output_resistance();
    test_resistance_results_are_independent();
    test_resistance_invalid();
    test_resistance_abort_resets_board();

    if (s_failures != 0) {
        printf("%d check(s) failed\n", s_failures);
        return 1;
    }
    printf("all checks passed\n");
    return 0;
}
