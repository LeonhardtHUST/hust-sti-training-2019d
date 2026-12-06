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

/** @brief 去掉首尾空白后把单字符命令行翻译成命令。 */
static host_link_command_t host_link_parse_line(void)
{
    uint32_t begin = 0U;
    uint32_t end = s_line_len;

    while ((begin < end) && host_link_is_space(s_line[begin])) {
        begin++;
    }
    while ((end > begin) && host_link_is_space(s_line[end - 1U])) {
        end--;
    }

    if (begin == end) {
        return NONE;
    }
    if ((end - begin) != 1U) {
        return UNKNOWN;
    }

    switch (s_line[begin]) {
    case 'C':
        return CAPTURE;
    case 'S':
        return SWEEP;
    case 'R':
        return RIN;
    case 'O':
        return ROUT;
    case 'A':
        return ABORT;
    case '?':
        return STATUS;
    case 'V':
        return VERSION;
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

void host_link_send_status(const char *state, const char *mode, uint32_t points,
                           uint32_t target, uint32_t cutoff_hz, uint32_t rin_ohm,
                           uint32_t rout_ohm, const char *error)
{
    if (state == NULL) {
        state = "UNKNOWN";
    }
    if (mode == NULL) {
        mode = "UNKNOWN";
    }
    if (error == NULL) {
        error = "NONE";
    }

    char line[160];
    host_link_send_line(line, sizeof(line),
                        snprintf(line, sizeof(line),
                                 "@STATUS state=%s,mode=%s,points=%lu,target=%lu,"
                                 "cutoff_hz=%lu,rin_ohm=%lu,rout_ohm=%lu,err=%s",
                                 state, mode, (unsigned long)points,
                                 (unsigned long)target, (unsigned long)cutoff_hz,
                                 (unsigned long)rin_ohm, (unsigned long)rout_ohm,
                                 error));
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
