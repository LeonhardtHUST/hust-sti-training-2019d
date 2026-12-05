/**
 * @file    test_measurement_state.c
 * @brief   measurement.c 的主机回归（L2）：用 Mock DDS / 采集 / 分析验证状态机。
 *
 * 编译时把 tests/host/stub 放在 include 最前面，替换 main.h，从而不依赖 HAL：
 *   gcc -std=c11 -Wall -Wextra -Werror \
 *       -I tests/host/stub -I Core/Inc -I app/inc \
 *       tests/host/test_measurement_state.c Core/Src/measurement.c \
 *       app/src/sweep_math.c -lm -o measurement_test
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "acquisition.h"
#include "measurement.h"
#include "signal_analysis.h"

static uint32_t s_tick_ms;
static bool s_dds_ready = true;
static bool s_never_done;
static bool s_acq_running;
static uint32_t s_done_at_ms;
static uint16_t s_ch1[ACQ_SAMPLES_PER_CHANNEL];
static uint16_t s_ch2[ACQ_SAMPLES_PER_CHANNEL];
static float s_input_vpp = 1.0f;
static float s_output_vpp = 10.0f;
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
    result->channel[0].vpp = s_input_vpp;
    result->channel[0].dc_offset = 1.65f;
    result->channel[1].vpp = s_output_vpp;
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
    s_input_vpp = 1.0f;
    s_output_vpp = 10.0f;
    measurement_init();
}

static void test_full_sweep(void)
{
    reset_fixture();
    expect_true("start full sweep", measurement_start());
    expect_true("target is 61 points", measurement_target_count() == 61u);
    expect_true("state active after start", measurement_is_active());
    expect_true("sweep reaches REPORT", poll_until_report(1000u));
    expect_true("state is REPORT", measurement_state() == MEASUREMENT_REPORT);
    expect_true("all 61 points stored", measurement_point_count() == 61u);
    expect_true("first point 100 Hz",
                measurement_points()[0].freq_hz == 100u);
    expect_true("last point 100 kHz",
                measurement_points()[60].freq_hz == 100000u);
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

int main(void)
{
    test_full_sweep();
    test_abort();
    test_dds_not_ready();
    test_acquire_timeout();
    test_signal_missing();

    if (s_failures != 0) {
        printf("%d check(s) failed\n", s_failures);
        return 1;
    }
    printf("all checks passed\n");
    return 0;
}
