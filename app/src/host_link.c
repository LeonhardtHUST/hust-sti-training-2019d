/**
 * @file    host_link.c
 * @brief   USB CDC 上位机命令通道：环形接收缓冲 + 文本行解析 + 控制应答。
 *
 * 并发模型：单生产者（USB 接收中断的 host_link_feed）/ 单消费者
 * （主循环的 host_link_poll）。生产者只写 s_rx_ring 与 s_rx_head，
 * 消费者只写 s_rx_tail；行解析状态只由主循环访问。
 *
 * 缓冲：环形 128 B（留一格区分空/满），单行最多 64 字符。超过 64 字符的
 * 行整行丢弃并置错误标志，下一次 host_link_poll() 返回 UNKNOWN；空行忽略。
 *
 * 应答：用 snprintf 组成一行，补 '\\n' 后交给 uart_stream_send_text()。
 * 后者会先等上一块 USB 数据发完，因此 "@OK" 不会插进波形 512 B 块中间。
 * 应答函数只能在主循环调用，模块本身不包含 HAL/main.h。
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "host_link.h"
#include "uart_stream.h"

/** @brief 接收环形缓冲字节数（实际可存 127 B）。 */
#define HOST_LINK_RX_RING_BYTES 128U

/** @brief 单行最大字符数（不含换行）。 */
#define HOST_LINK_LINE_MAX 64U

/** @brief 行缓冲长度，多留一字节放结束符。 */
#define HOST_LINK_LINE_BUF (HOST_LINK_LINE_MAX + 1U)

/** @brief 接收环形缓冲；volatile 防止编译器把数据搬运重排到 head 更新之后。 */
static volatile uint8_t s_rx_ring[HOST_LINK_RX_RING_BYTES];

/** @brief 生产者位置（USB ISR 写）。 */
static volatile uint32_t s_rx_head;

/** @brief 消费者位置（主循环写）。 */
static volatile uint32_t s_rx_tail;

/** @brief 环形缓冲曾经溢出，主循环需要报告一次 UNKNOWN。 */
static volatile bool s_ring_overflow;

/** @brief 当前行的字符缓冲。 */
static char s_line[HOST_LINK_LINE_BUF];

/** @brief 当前行已累积的字符数。 */
static uint32_t s_line_len;

/** @brief 当前行已超长，后续字符丢弃到换行为止。 */
static bool s_line_overflow;

/** @brief 最近一条命令解析出的整数参数（最多 4 个，供 W 使用）。 */
static uint32_t s_args[4];

/** @brief 最近一条命令的参数个数。 */
static uint32_t s_arg_count;

/** @brief 最近一条命令的参数是否全部解析成功。 */
static bool s_args_valid;

/** @brief 把已格式化的一行补 '\\n' 并发出（超长时截断，不越界）。 */
static void host_link_send_line(char *line, size_t capacity, int formatted)
{
    if (formatted < 0) {
        return;
    }

    size_t len = (size_t)formatted;
    if (len > (capacity - 2U)) {
        len = capacity - 2U;
    }

    line[len] = '\n';
    line[len + 1U] = '\0';
    uart_stream_send_text(line);
}

/** @brief 行内可忽略的空白（'\\r' 兼容 "\\r\\n"）。 */
static bool host_link_is_space(char c)
{
    return (c == ' ') || (c == '\t') || (c == '\r');
}

/** @brief 严格解析一段十进制无符号整数，拒绝符号、空串和溢出。 */
static bool host_link_parse_u32(const char *text, uint32_t length, uint32_t *value)
{
    if ((text == NULL) || (value == NULL) || (length == 0U)) {
        return false;
    }

    uint32_t parsed = 0U;
    for (uint32_t i = 0U; i < length; i++) {
        const char c = text[i];
        if ((c < '0') || (c > '9')) {
            return false;
        }
        const uint32_t digit = (uint32_t)(c - '0');
        if (parsed > ((UINT32_MAX - digit) / 10U)) {
            return false;
        }
        parsed = (parsed * 10U) + digit;
    }

    *value = parsed;
    return true;
}

/** @brief 解析命令 token 之后的 expected 个空格分隔整数。 */
static bool host_link_parse_args(uint32_t position, uint32_t end, uint32_t expected)
{
    uint32_t count = 0U;

    while (position < end) {
        while ((position < end) && host_link_is_space(s_line[position])) {
            position++;
        }
        if (position >= end) {
            break;
        }

        const uint32_t start = position;
        while ((position < end) && !host_link_is_space(s_line[position])) {
            position++;
        }

        if ((count >= expected) ||
            !host_link_parse_u32(&s_line[start], position - start, &s_args[count])) {
            return false;
        }
        count++;
    }

    if (count != expected) {
        return false;
    }

    s_arg_count = count;
    s_args_valid = true;
    return true;
}

/** @brief 去掉首尾空白后把命令行翻译成命令，并保留 W/D/T/K 的整数参数。 */
static host_link_command_t host_link_parse_line(void)
{
    uint32_t begin = 0U;
    uint32_t end = s_line_len;

    s_arg_count = 0U;
    s_args_valid = false;

    while ((begin < end) && host_link_is_space(s_line[begin])) {
        begin++;
    }
    while ((end > begin) && host_link_is_space(s_line[end - 1U])) {
        end--;
    }

    if (begin == end) {
        return NONE;
    }

    uint32_t token_end = begin;
    while ((token_end < end) && !host_link_is_space(s_line[token_end])) {
        token_end++;
    }

    const uint32_t token_length = token_end - begin;
    if (token_length != 1U) {
        return UNKNOWN;
    }

    uint32_t argument_start = token_end;
    while ((argument_start < end) && host_link_is_space(s_line[argument_start])) {
        argument_start++;
    }
    const bool has_arguments = (argument_start < end);

    switch (s_line[begin]) {
    case 'C':
        return has_arguments ? UNKNOWN : CAPTURE;
    case 'S':
        return has_arguments ? UNKNOWN : SWEEP;
    case 'L':
        return has_arguments ? UNKNOWN : LOOP;
    case 'R':
        return has_arguments ? UNKNOWN : RIN;
    case 'O':
        return has_arguments ? UNKNOWN : ROUT;
    case 'A':
        return has_arguments ? UNKNOWN : ABORT;
    case '?':
        return has_arguments ? UNKNOWN : STATUS;
    case 'V':
        return has_arguments ? UNKNOWN : VERSION;
    case 'F':
        return has_arguments ? UNKNOWN : DIAGNOSE;
    case 'W':
        return host_link_parse_args(argument_start, end, 4U) ? SWEEP_CONFIG
                                                             : BAD_ARG;
    case 'D':
        return host_link_parse_args(argument_start, end, 1U) ? DOUBLE_CLICK
                                                             : BAD_ARG;
    case 'T':
        return host_link_parse_args(argument_start, end, 1U) ? CLICK_TEST
                                                             : BAD_ARG;
    case 'K':
        return host_link_parse_args(argument_start, end, 2U) ? DDS_HOLD
                                                             : BAD_ARG;
    default:
        return UNKNOWN;
    }
}

void host_link_init(void)
{
    s_rx_head = 0U;
    s_rx_tail = 0U;
    s_ring_overflow = false;
    s_line_len = 0U;
    s_line_overflow = false;
    s_arg_count = 0U;
    s_args_valid = false;
}

void host_link_feed(const uint8_t *data, uint32_t len)
{
    if (data == NULL) {
        return;
    }

    uint32_t head = s_rx_head;
    for (uint32_t i = 0U; i < len; i++) {
        const uint32_t next = (head + 1U) % HOST_LINK_RX_RING_BYTES;
        if (next == s_rx_tail) {
            /* 缓冲满：丢掉本次剩余字节，让主循环知道有命令被截断。 */
            s_ring_overflow = true;
            break;
        }
        s_rx_ring[head] = data[i];
        head = next;
    }
    s_rx_head = head;
}

host_link_command_t host_link_poll(void)
{
    if (s_ring_overflow) {
        /* 溢出期间丢了字节，队列里剩下的是不可信的半行：全部丢弃并报告一次。 */
        s_ring_overflow = false;
        s_rx_tail = s_rx_head;
        s_line_len = 0U;
        s_line_overflow = false;
        return UNKNOWN;
    }

    while (s_rx_tail != s_rx_head) {
        const uint8_t byte = s_rx_ring[s_rx_tail];
        s_rx_tail = (s_rx_tail + 1U) % HOST_LINK_RX_RING_BYTES;

        if (byte == (uint8_t)'\n') {
            if (s_line_overflow) {
                s_line_len = 0U;
                s_line_overflow = false;
                return UNKNOWN;
            }

            s_line[s_line_len] = '\0';
            const host_link_command_t command = host_link_parse_line();
            s_line_len = 0U;
            if (command != NONE) {
                return command;
            }
            /* 空行：忽略，继续取下一行。 */
            continue;
        }

        if (s_line_overflow) {
            continue;
        }
        if (s_line_len >= HOST_LINK_LINE_MAX) {
            s_line_overflow = true;
            continue;
        }
        s_line[s_line_len] = (char)byte;
        s_line_len++;
    }

    return NONE;
}

bool host_link_get_arg_u32(uint32_t index, uint32_t *value)
{
    if (!s_args_valid || (value == NULL) || (index >= s_arg_count)) {
        return false;
    }

    *value = s_args[index];
    return true;
}

bool host_link_get_sweep_config(host_link_sweep_config_t *config)
{
    if (!s_args_valid || (config == NULL) || (s_arg_count != 4U)) {
        return false;
    }

    config->f_min_hz = s_args[0];
    config->f_max_hz = s_args[1];
    config->points = s_args[2];
    config->settle_ms = s_args[3];
    return true;
}

void host_link_send_ok(const char *command)
{
    if (command == NULL) {
        return;
    }

    char line[32];
    host_link_send_line(line, sizeof(line), snprintf(line, sizeof(line), "@OK %s", command));
}

void host_link_send_error(const char *code)
{
    if (code == NULL) {
        return;
    }

    char line[32];
    host_link_send_line(line, sizeof(line), snprintf(line, sizeof(line), "@ERR %s", code));
}

void host_link_send_status(const host_link_status_t *status)
{
    if (status == NULL) {
        return;
    }

    const char *state = (status->state != NULL) ? status->state : "UNKNOWN";
    const char *mode = (status->mode != NULL) ? status->mode : "UNKNOWN";
    const char *error = (status->error != NULL) ? status->error : "NONE";

    char line[256];
    host_link_send_line(line, sizeof(line),
                        snprintf(line, sizeof(line),
                                 "@STATUS state=%s,mode=%s,points=%lu,target=%lu,"
                                 "cutoff_hz=%lu,rin_ohm=%lu,rout_ohm=%lu,err=%s,"
                                 "fmin=%lu,fmax=%lu,cfgpts=%lu,settle=%lu,"
                                 "dbl=%lu,test=%u,loop=%u",
                                 state, mode, (unsigned long)status->points,
                                 (unsigned long)status->target,
                                 (unsigned long)status->cutoff_hz,
                                 (unsigned long)status->rin_ohm,
                                 (unsigned long)status->rout_ohm, error,
                                 (unsigned long)status->f_min_hz,
                                 (unsigned long)status->f_max_hz,
                                 (unsigned long)status->config_points,
                                 (unsigned long)status->settle_ms,
                                 (unsigned long)status->double_click_ms,
                                 (unsigned)status->click_test,
                                 (unsigned)status->continuous));
}

void host_link_send_click(uint32_t interval_ms, uint32_t threshold_ms,
                          uint8_t ok, uint32_t count, uint8_t first)
{
    char line[128];
    host_link_send_line(line, sizeof(line),
                        snprintf(line, sizeof(line),
                                 "@CLICK ms=%lu,thr=%lu,ok=%u,n=%lu,first=%u",
                                 (unsigned long)interval_ms,
                                 (unsigned long)threshold_ms, (unsigned)ok,
                                 (unsigned long)count, (unsigned)first));
}

void host_link_send_fault(const host_link_fault_t *fault)
{
    if (fault == NULL) {
        return;
    }

    const char *code = (fault->code != NULL) ? fault->code : "UNKNOWN";
    const char *alt = (fault->runner_up != NULL) ? fault->runner_up : "UNKNOWN";

    char line[256];
    host_link_send_line(line, sizeof(line),
                        snprintf(line, sizeof(line),
                                 "@FAULT code=%s,conf=%u,alt=%s,altconf=%u,"
                                 "flags=%lu,rin=%lu,rout=%lu,mid=%ld,"
                                 "shape=%ld,hf=%ld,fl=%lu,fh=%lu",
                                 code, (unsigned)fault->confidence, alt,
                                 (unsigned)fault->runner_up_confidence,
                                 (unsigned long)fault->flags,
                                 (unsigned long)fault->rin_ohm,
                                 (unsigned long)fault->rout_ohm,
                                 (long)fault->gain_mid_cdb,
                                 (long)fault->low_shape_cdb,
                                 (long)fault->hf_droop_cdb,
                                 (unsigned long)fault->f_low_hz,
                                 (unsigned long)fault->f_high_hz));
}

void host_link_send_version(const char *version)
{
    if (version == NULL) {
        return;
    }

    char line[48];
    host_link_send_line(line, sizeof(line),
                        snprintf(line, sizeof(line), "@VERSION %s", version));
}
