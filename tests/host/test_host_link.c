/**
 * @file    test_host_link.c
 * @brief   host_link.c 的主机回归（L2）：环形缓冲、行解析与应答文本。
 *
 * 不依赖 HAL / USB，直接用主机 GCC 编译：
 *   gcc -std=c11 -Wall -Wextra -Werror -I Core/Inc -I app/inc \
 *       tests/host/test_host_link.c app/src/host_link.c -lm -o host_link_test
 *
 * uart_stream_send_text() 由本文件提供 stub，记录最近一条应答文本。
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "host_link.h"

/** @brief host_link 的行缓冲上限（协议约定，见 host_link.c）。 */
#define TEST_LINE_MAX 64U

/** @brief 最近一次交给 uart_stream_send_text() 的文本。 */
static char s_last_text[256];

/** @brief uart_stream_send_text() 被调用的次数。 */
static unsigned s_send_count;

static int s_failures;

void uart_stream_send_text(const char *text)
{
    if (text == NULL) {
        return;
    }
    (void)snprintf(s_last_text, sizeof(s_last_text), "%s", text);
    s_send_count++;
}

static void expect_command(const char *label, const char *input,
                           host_link_command_t expected)
{
    host_link_feed((const uint8_t *)input, (uint32_t)strlen(input));
    const host_link_command_t actual = host_link_poll();

    if (actual != expected) {
        printf("FAIL %-34s command actual=%d expected=%d\n", label, (int)actual,
               (int)expected);
        s_failures++;
    } else {
        printf("ok   %-34s command=%d\n", label, (int)actual);
    }
}

static void expect_empty(const char *label)
{
    const host_link_command_t actual = host_link_poll();

    if (actual != NONE) {
        printf("FAIL %-34s expected NONE, actual=%d\n", label, (int)actual);
        s_failures++;
    } else {
        printf("ok   %-34s command=NONE\n", label);
    }
}

static void expect_text(const char *label, const char *expected)
{
    if (strcmp(s_last_text, expected) != 0) {
        printf("FAIL %-34s actual=\"%s\" expected=\"%s\"\n", label, s_last_text,
               expected);
        s_failures++;
    } else {
        printf("ok   %-34s \"%s\"\n", label, s_last_text);
    }
}

static void test_parse_commands(void)
{
    host_link_init();

    expect_command("single C", "C\n", CAPTURE);
    expect_empty("nothing after C");
    expect_command("single S", "S\n", SWEEP);
    expect_command("single R", "R\n", RIN);
    expect_command("single O", "O\n", ROUT);
    expect_command("single A", "A\n", ABORT);
    expect_command("single ?", "?\n", STATUS);
    expect_command("single V", "V\n", VERSION);
    expect_command("single F", "F\n", DIAGNOSE);
    expect_command("unknown X", "X\n", UNKNOWN);
    expect_command("lowercase c", "c\n", UNKNOWN);
    expect_command("two letters", "CC\n", UNKNOWN);
}

static void test_hold_command(void)
{
    host_link_init();

    expect_command("hold K 1000 1023", "K 1000 1023\n", DDS_HOLD);

    uint32_t freq_hz = 0U;
    uint32_t asf = 0U;
    if (!host_link_get_arg_u32(0U, &freq_hz) ||
        !host_link_get_arg_u32(1U, &asf) || (freq_hz != 1000U) ||
        (asf != 1023U) || host_link_get_arg_u32(2U, &freq_hz)) {
        printf("FAIL %-34s freq/asf arguments mismatch\n", "hold arguments");
        s_failures++;
    } else {
        printf("ok   %-34s freq=%u asf=%u\n", "hold arguments", freq_hz, asf);
    }

    expect_command("hold missing asf", "K 1000\n", BAD_ARG);
    expect_command("hold extra argument", "K 1000 1023 7\n", BAD_ARG);
    expect_command("hold non-numeric", "K 1k 1023\n", BAD_ARG);
    expect_command("hold negative", "K -1 1023\n", BAD_ARG);
    expect_command("hold u32 overflow", "K 1000 4294967296\n", BAD_ARG);
}

static void test_crlf_and_chunks(void)
{
    host_link_init();

    /* 命令跨 chunk 拼接：C 与换行分两次送入。 */
    host_link_feed((const uint8_t *)"C", 1U);
    expect_empty("partial C waits for newline");
    host_link_feed((const uint8_t *)"\n", 1U);
    if (host_link_poll() != CAPTURE) {
        printf("FAIL %-34s expected CAPTURE\n", "C split across chunks");
        s_failures++;
    } else {
        printf("ok   %-34s command=CAPTURE\n", "C split across chunks");
    }

    /* \r\n：分片位置落在 \r 与 \n 之间。 */
    host_link_feed((const uint8_t *)"?\r", 2U);
    expect_empty("partial ?\\r waits for \\n");
    host_link_feed((const uint8_t *)"\n", 1U);
    if (host_link_poll() != STATUS) {
        printf("FAIL %-34s expected STATUS\n", "? split before \\n");
        s_failures++;
    } else {
        printf("ok   %-34s command=STATUS\n", "? split before \\n");
    }

    /* 一个 chunk 里多行：逐次取，一次一条。 */
    host_link_feed((const uint8_t *)"C\r\nS\r\nV\r\n", 12U);
    if ((host_link_poll() != CAPTURE) || (host_link_poll() != SWEEP) ||
        (host_link_poll() != VERSION) || (host_link_poll() != NONE)) {
        printf("FAIL %-34s expected C,S,V,NONE\n", "three lines in one chunk");
        s_failures++;
    } else {
        printf("ok   %-34s C,S,V,NONE\n", "three lines in one chunk");
    }
}

static void test_empty_and_overlong(void)
{
    host_link_init();

    expect_command("empty lines skipped", "\n\r\n\n\t \nA\n", ABORT);

    /* 64 字符整行合法；65 字符超长，整行丢弃。 */
    char max_line[TEST_LINE_MAX + 2U];
    char over_line[TEST_LINE_MAX + 3U];
    memset(max_line, ' ', sizeof(max_line));
    memset(over_line, ' ', sizeof(over_line));
    max_line[0] = 'C';
    max_line[sizeof(max_line) - 2] = '\n';
    max_line[sizeof(max_line) - 1] = '\0';
    over_line[0] = 'C';
    over_line[sizeof(over_line) - 2] = '\n';
    over_line[sizeof(over_line) - 1] = '\0';

    expect_command("64-char line accepted", max_line, CAPTURE);
    expect_command("65-char line discarded", over_line, UNKNOWN);
    expect_command("recovers after overlong", "V\n", VERSION);
}

static void test_ring_overflow(void)
{
    host_link_init();

    /* 超过环形缓冲容量且不带换行：主循环应报告一次 UNKNOWN 后恢复。 */
    uint8_t burst[200];
    memset(burst, 'x', sizeof(burst));
    host_link_feed(burst, (uint32_t)sizeof(burst));

    if (host_link_poll() != UNKNOWN) {
        printf("FAIL %-34s expected UNKNOWN\n", "ring overflow");
        s_failures++;
    } else {
        printf("ok   %-34s command=UNKNOWN\n", "ring overflow");
    }
    expect_command("recovers after ring overflow", "C\n", CAPTURE);
}

static void test_responses(void)
{
    host_link_init();

    const unsigned before = s_send_count;

    host_link_send_ok("C");
    expect_text("ok C", "@OK C\n");
    host_link_send_ok("S");
    expect_text("ok S", "@OK S\n");
    host_link_send_ok("R");
    expect_text("ok R", "@OK R\n");
    host_link_send_ok("O");
    expect_text("ok O", "@OK O\n");
    host_link_send_ok("A");
    expect_text("ok A", "@OK A\n");

    host_link_send_error("BUSY");
    expect_text("err BUSY", "@ERR BUSY\n");
    host_link_send_error("DDS");
    expect_text("err DDS", "@ERR DDS\n");
    host_link_send_error("SWEEP");
    expect_text("err SWEEP", "@ERR SWEEP\n");
    host_link_send_error("ACQ");
    expect_text("err ACQ", "@ERR ACQ\n");
    host_link_send_error("CMD");
    expect_text("err CMD", "@ERR CMD\n");

    host_link_send_version("2019d/1");
    expect_text("version", "@VERSION 2019d/1\n");

    const host_link_status_t idle_status = {
        .state = "IDLE", .mode = "SWEEP", .error = "NONE",
        .f_min_hz = 100U, .f_max_hz = 100000U, .config_points = 61U,
        .settle_ms = 10U, .double_click_ms = 450U, .click_test = 0U,
    };
    host_link_send_status(&idle_status);
    expect_text("status idle",
                "@STATUS state=IDLE,mode=SWEEP,points=0,target=0,cutoff_hz=0,"
                "rin_ohm=0,rout_ohm=0,err=NONE,fmin=100,fmax=100000,cfgpts=61,"
                "settle=10,dbl=450,test=0,loop=0\n");

    const host_link_status_t run_status = {
        .state = "SET_FREQ", .mode = "SWEEP", .error = "NONE",
        .points = 12U, .target = 61U, .cutoff_hz = 3456U,
        .f_min_hz = 100U, .f_max_hz = 100000U, .config_points = 61U,
        .settle_ms = 10U, .double_click_ms = 450U, .click_test = 1U,
    };
    host_link_send_status(&run_status);
    expect_text("status running",
                "@STATUS state=SET_FREQ,mode=SWEEP,points=12,target=61,"
                "cutoff_hz=3456,rin_ohm=0,rout_ohm=0,err=NONE,fmin=100,"
                "fmax=100000,cfgpts=61,settle=10,dbl=450,test=1,loop=0\n");

    const host_link_status_t error_status = {
        .state = "ERROR", .mode = "SWEEP", .error = "SIGNAL",
        .points = 61U, .target = 61U, .cutoff_hz = 4294967295U,
        .rin_ohm = 2064U, .f_min_hz = 100U, .f_max_hz = 100000U,
        .config_points = 61U, .settle_ms = 10U, .double_click_ms = 450U,
    };
    host_link_send_status(&error_status);
    expect_text("status max values",
                "@STATUS state=ERROR,mode=SWEEP,points=61,target=61,"
                "cutoff_hz=4294967295,rin_ohm=2064,rout_ohm=0,err=SIGNAL,"
                "fmin=100,fmax=100000,cfgpts=61,settle=10,dbl=450,test=0,loop=0\n");

    const host_link_status_t rout_status = {
        .state = "REPORT", .mode = "ROUT", .error = "NONE",
        .rout_ohm = 2818U, .f_min_hz = 100U, .f_max_hz = 100000U,
        .config_points = 61U, .settle_ms = 10U, .double_click_ms = 450U,
    };
    host_link_send_status(&rout_status);
    expect_text("status resistance",
                "@STATUS state=REPORT,mode=ROUT,points=0,target=0,cutoff_hz=0,"
                "rin_ohm=0,rout_ohm=2818,err=NONE,fmin=100,fmax=100000,"
                "cfgpts=61,settle=10,dbl=450,test=0,loop=0\n");

    const host_link_status_t max_status = {
        .state = "UNKNOWN", .mode = "UNKNOWN", .error = "TIMEOUT",
        .points = 4294967295U, .target = 4294967295U,
        .cutoff_hz = 4294967295U, .rin_ohm = 4294967295U,
        .rout_ohm = 4294967295U, .f_min_hz = 4294967295U,
        .f_max_hz = 4294967295U, .config_points = 4294967295U,
        .settle_ms = 4294967295U, .double_click_ms = 4294967295U,
        .click_test = 255U,
    };
    host_link_send_status(&max_status);
    expect_text("status absolute max",
                "@STATUS state=UNKNOWN,mode=UNKNOWN,points=4294967295,"
                "target=4294967295,cutoff_hz=4294967295,rin_ohm=4294967295,"
                "rout_ohm=4294967295,err=TIMEOUT,fmin=4294967295,"
                "fmax=4294967295,cfgpts=4294967295,settle=4294967295,"
                "dbl=4294967295,test=255,loop=0\n");

    const host_link_fault_t fault = {
        .code = "R1_OPEN", .runner_up = "R4_OPEN", .confidence = 92U,
        .runner_up_confidence = 89U, .flags = 0U, .rin_ohm = 15000U,
        .rout_ohm = 2000U, .gain_mid_cdb = -5188, .low_shape_cdb = 5869,
        .hf_droop_cdb = -2407, .f_low_hz = 0U, .f_high_hz = 0U,
    };
    host_link_send_fault(&fault);
    expect_text("fault",
                "@FAULT code=R1_OPEN,conf=92,alt=R4_OPEN,altconf=89,flags=0,"
                "rin=15000,rout=2000,mid=-5188,shape=5869,hf=-2407,fl=0,fh=0\n");
    const unsigned before_null = s_send_count;
    host_link_send_fault(NULL);
    if (s_send_count != before_null) {
        printf("FAIL %-34s send_count changed on NULL\n", "fault null");
        s_failures++;
    } else {
        printf("ok   %-34s no send\n", "fault null");
    }

    if (s_send_count != (before + 17U)) {
        printf("FAIL %-34s send_count=%u expected=%u\n", "send count", s_send_count,
               before + 17U);
        s_failures++;
    } else {
        printf("ok   %-34s send_count=%u\n", "send count", s_send_count);
    }
}

int main(void)
{
    test_parse_commands();
    test_hold_command();
    test_crlf_and_chunks();
    test_empty_and_overlong();
    test_ring_overflow();
    test_responses();

    if (s_failures != 0) {
        printf("%d host_link test(s) failed\n", s_failures);
        return 1;
    }
    printf("all host_link tests passed\n");
    return 0;
}
