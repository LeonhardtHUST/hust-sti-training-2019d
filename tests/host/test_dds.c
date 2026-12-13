/**
 * @file    test_dds.c
 * @brief   dds.c 的主机回归（L2）：用 Mock 总线核对 AD9959 寄存器编码。
 *
 * 不依赖 HAL，直接用主机 GCC 编译：
 *   gcc -std=c11 -Wall -Wextra -Werror -I Core/Inc \
 *       tests/host/test_dds.c Core/Src/dds.c -lm -o dds_test
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "dds.h"

#define MAX_WRITES 64u

typedef struct {
    uint8_t data[8];
    uint32_t len;
} write_record_t;

static write_record_t s_writes[MAX_WRITES];
static uint32_t s_write_count;
static uint32_t s_reset_count;
static uint32_t s_io_update_count;
static bool s_write_ok = true;
static int s_failures;

static bool mock_write(const uint8_t *data, uint32_t len)
{
    if (!s_write_ok) {
        return false;
    }
    if (s_write_count >= MAX_WRITES) {
        return false;
    }
    if ((data == NULL) || (len > sizeof(s_writes[0].data))) {
        return false;
    }

    memcpy(s_writes[s_write_count].data, data, len);
    s_writes[s_write_count].len = len;
    s_write_count++;
    return true;
}

static void mock_reset(bool asserted)
{
    (void)asserted;
    s_reset_count++;
}

static void mock_io_update(void)
{
    s_io_update_count++;
}

static void mock_delay_ms(uint32_t ms)
{
    (void)ms;
}

static const dds_bus_t s_bus = {
    .write = mock_write,
    .reset = mock_reset,
    .io_update = mock_io_update,
    .delay_ms = mock_delay_ms,
};

static void reset_capture(void)
{
    s_write_count = 0u;
    s_reset_count = 0u;
    s_io_update_count = 0u;
    s_write_ok = true;
}

static const write_record_t *find_last_write(uint8_t address)
{
    for (uint32_t i = s_write_count; i > 0u; i--) {
        const write_record_t *record = &s_writes[i - 1u];
        if ((record->len >= 1u) && (record->data[0] == address)) {
            return record;
        }
    }
    return NULL;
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

static void expect_bytes(const char *label, const write_record_t *record,
                         const uint8_t *expected, uint32_t len)
{
    if ((record == NULL) || (record->len != (len + 1u)) ||
        (memcmp(&record->data[1], expected, len) != 0)) {
        printf("FAIL %s\n", label);
        if (record != NULL) {
            printf("     got len=%lu:", (unsigned long)record->len);
            for (uint32_t i = 0u; i < record->len; i++) {
                printf(" %02X", record->data[i]);
            }
            printf("\n");
        }
        s_failures++;
    } else {
        printf("ok   %s\n", label);
    }
}

static void test_init(void)
{
    reset_capture();
    const dds_config_t config = {
        .ref_clk_hz = 25000000u,
        .sysclk_hz = 500000000u,
        .channel_mask = 0x01u,
    };

    expect_true("dds_init", dds_init(&s_bus, &config));
    expect_true("dds_is_ready", dds_is_ready());
    expect_true("dds_sysclk_hz", dds_sysclk_hz() == 500000000u);
    expect_true("reset pulsed", s_reset_count == 2u);
    expect_true("io_update pulsed", s_io_update_count > 0u);

    const write_record_t *csr = find_last_write(0x00u);
    const uint8_t expected_csr = 0x10u;
    expect_bytes("CSR channel 0", csr, &expected_csr, 1u);

    const write_record_t *fr1 = find_last_write(0x01u);
    const uint8_t expected_fr1[3] = { 0xD0u, 0x00u, 0x00u };
    expect_bytes("FR1 PLL x20 + VCO high", fr1, expected_fr1, 3u);

    const write_record_t *acr = find_last_write(0x06u);
    const uint8_t expected_acr[3] = { 0x00u, 0x13u, 0xFFu };
    expect_bytes("ACR full-scale ASF", acr, expected_acr, 3u);
}

static void test_frequency(void)
{
    reset_capture();
    expect_true("set 1 kHz", dds_set_frequency(0u, 1000u));

    const write_record_t *ftw = find_last_write(0x04u);
    const uint8_t expected[4] = { 0x00u, 0x00u, 0x21u, 0x8Eu };
    expect_bytes("CFTW0 for 1 kHz @ 500 MHz", ftw, expected, 4u);

    expect_true("reject 0 Hz", !dds_set_frequency(0u, 0u));
    expect_true("reject channel 4", !dds_set_frequency(4u, 1000u));
    expect_true("reject above Nyquist", !dds_set_frequency(0u, 250000001u));
}

static void test_phase(void)
{
    reset_capture();
    expect_true("set +90 deg", dds_set_phase(0u, 90.0f));
    const uint8_t expected_90[2] = { 0x10u, 0x00u };
    expect_bytes("CPOW0 +90 deg", find_last_write(0x05u), expected_90, 2u);

    reset_capture();
    expect_true("set -90 deg", dds_set_phase(0u, -90.0f));
    const uint8_t expected_270[2] = { 0x30u, 0x00u };
    expect_bytes("CPOW0 -90 deg -> 270 deg", find_last_write(0x05u),
                 expected_270, 2u);
}

static void test_amplitude(void)
{
    reset_capture();
    expect_true("set ASF 512", dds_set_amplitude(0u, 512u));
    const uint8_t expected[3] = { 0x00u, 0x12u, 0x00u };
    expect_bytes("ACR ASF 512", find_last_write(0x06u), expected, 3u);
    expect_true("reject ASF 1024", !dds_set_amplitude(0u, 1024u));
}

static void test_channel_mask(void)
{
    reset_capture();
    expect_true("enable all channels", dds_set_channel_mask(0x0Fu));
    const uint8_t expected = 0xF0u;
    expect_bytes("CSR all channels", find_last_write(0x00u), &expected, 1u);
    expect_true("reject mask 0x10", !dds_set_channel_mask(0x10u));
}

static void test_shared_output(void)
{
    expect_true("enable CH0 and CH1", dds_set_channel_mask(0x03u));
    const uint8_t csr = 0x30u;
    const uint8_t ftw[4] = { 0x00u, 0x00u, 0x21u, 0x8Eu };
    const uint8_t muted_acr[3] = { 0x00u, 0x10u, 0x00u };

    reset_capture();
    expect_true("set 2 Hz", dds_set_enabled_frequency(2u));
    expect_true("2 Hz quantized FTW", dds_programmed_hz() > 1.979f &&
                dds_programmed_hz() < 1.980f);
    reset_capture();
    expect_true("set both channels to 1 kHz", dds_set_enabled_frequency(1000u));
    expect_bytes("select CH0 and CH1 before frequency write", &s_writes[0], &csr, 1u);
    expect_bytes("shared 1 kHz CFTW0", find_last_write(0x04u), ftw, 4u);
    expect_true("one shared frequency write and update",
                s_write_count == 3u && s_io_update_count == 1u);

    reset_capture();
    expect_true("mute both channels", dds_set_enabled_amplitude(0u));
    expect_bytes("select CH0 and CH1 before amplitude write", &s_writes[0], &csr, 1u);
    expect_bytes("shared zero ASF ACR", find_last_write(0x06u), muted_acr, 3u);
    expect_true("one shared amplitude write and update",
                s_write_count == 3u && s_io_update_count == 1u);
}

static void test_write_failure(void)
{
    reset_capture();
    s_write_ok = false;
    expect_true("write failure propagates", !dds_set_frequency(0u, 2000u));
    s_write_ok = true;
}

int main(void)
{
    test_init();
    test_frequency();
    test_phase();
    test_amplitude();
    test_channel_mask();
    test_shared_output();
    test_write_failure();

    if (s_failures != 0) {
        printf("%d check(s) failed\n", s_failures);
        return 1;
    }
    printf("all checks passed\n");
    return 0;
}
