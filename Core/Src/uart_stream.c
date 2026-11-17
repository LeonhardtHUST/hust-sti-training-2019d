/**
 * @file    uart_stream.c
 * @brief   把整帧采样数据经 USB CDC（虚拟串口）输出给上位机。
 *
 * 帧格式：VOFA+ **FireWater 文本**协议。每个采样点一行，两个通道用逗号分隔、
 * 换行结尾：
 *
 *     ch1_value,ch2_value\n
 *
 * 数值是 ADC 原始码值（0..4095）的十进制字符串。一帧恰好
 * ACQ_SAMPLES_PER_CHANNEL（800）行，覆盖 CH1 / CH2 各 800 点、共 1600 点。
 * 上位机 VOFA+ 选 FireWater 协议、2 个通道即可直接画两路波形。
 *
 * 发送方式：USB FS CDC（PA11/PA12，USB 时钟 48 MHz 由 HSI48 提供）。
 *   - CDC_Transmit_FS() 本身非阻塞，调用后立刻返回，完成由 USB 中断推进；
 *   - 但发送缓冲在 TxState 归零前不能覆盖，故按 UART_STREAM_CHUNK_BYTES
 *     分块：填满一块就交给 CDC，并等上一块真正发完再复用缓冲；
 *   - 每次等待都有上限 UART_STREAM_TX_TIMEOUT_MS；USB 未枚举
 *     （dev_state != USBD_STATE_CONFIGURED）或等待超时立即返回 false，
 *     不会在忙等里卡死主循环；
 *   - 一帧文本约 8 KB，USB FS 批量传输典型 0.7~1 MB/s，整帧约 10~15 ms。
 *     采集是按键单次触发的 2 ms 一帧，这里不构成连续流；若以后要连续采集，
 *     需要降采样或改 justfloat 二进制。
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "main.h"
#include "uart_stream.h"

#include "usbd_cdc.h"
#include "usbd_cdc_if.h"
#include "usbd_def.h"

/* CDC 类句柄由 CubeMX 生成的 USB_Device/App/usbd_cdc_if.c 定义，没有头文件声明。 */
extern USBD_HandleTypeDef hUsbDeviceFS;

/** @brief 每个 CDC 发送块的字节数。 */
#define UART_STREAM_CHUNK_BYTES 512U

/** @brief 单行 "ch1,ch2\n" 的最大长度（4 + 1 + 4 + 1）。 */
#define UART_STREAM_LINE_MAX 16U

/** @brief 单次等待 USB 发送完成的超时（ms）。 */
#define UART_STREAM_TX_TIMEOUT_MS 20U

/** @brief 待发送的文本块；发送期间由 USB 栈引用，不能覆盖。 */
static uint8_t s_tx_buf[UART_STREAM_CHUNK_BYTES];

/** @brief s_tx_buf 中已填充、尚未交给 CDC 的字节数。 */
static size_t s_tx_len;

/** @brief uart_stream_init() 是否已调用。 */
static bool s_initialized;

/**
 * @brief USB CDC 是否已完成枚举、可以发送。
 */
static bool stream_usb_ready(void)
{
    const USBD_CDC_HandleTypeDef *hcdc =
        (const USBD_CDC_HandleTypeDef *)hUsbDeviceFS.pClassData;

    return (hUsbDeviceFS.dev_state == USBD_STATE_CONFIGURED) && (hcdc != NULL);
}

/**
 * @brief 上一块是否已发送完毕（TxState == 0），发送缓冲可以复用。
 */
static bool stream_tx_idle(void)
{
    const USBD_CDC_HandleTypeDef *hcdc =
        (const USBD_CDC_HandleTypeDef *)hUsbDeviceFS.pClassData;

    return (hUsbDeviceFS.dev_state == USBD_STATE_CONFIGURED) && (hcdc != NULL) &&
           (hcdc->TxState == 0U);
}

/**
 * @brief 把 s_tx_buf 里已填的字节交给 CDC。
 * @retval true  已入队（缓冲区要到 TxState 归零后才能复用）
 * @retval false 未枚举、CDC 忙到超时或返回错误
 */
static bool stream_flush(void)
{
    if (s_tx_len == 0U) {
        return true;
    }
    if (!stream_usb_ready()) {
        s_tx_len = 0U;
        return false;
    }

    uint32_t start = HAL_GetTick();
    for (;;) {
        uint8_t rc = CDC_Transmit_FS(s_tx_buf, (uint16_t)s_tx_len);
        if (rc == USBD_OK) {
            s_tx_len = 0U;
            return true;
        }
        if (!stream_usb_ready() || ((HAL_GetTick() - start) >= UART_STREAM_TX_TIMEOUT_MS)) {
            s_tx_len = 0U;
            return false;
        }
    }
}

/**
 * @brief 等上一块发送完成，允许安全复用 s_tx_buf。
 * @retval true  空闲
 * @retval false 超时或 USB 已断开
 */
static bool stream_wait_idle(void)
{
    uint32_t start = HAL_GetTick();

    while (!stream_tx_idle()) {
        if ((HAL_GetTick() - start) >= UART_STREAM_TX_TIMEOUT_MS) {
            return false;
        }
    }
    return true;
}

/**
 * @brief 把一段文本追加进块缓冲，满了就自动分块发送。
 * @retval true  全部入队
 * @retval false 发送失败/超时（已输出的部分不回收，由调用方按整帧失败处理）
 */
static bool stream_write(const char *data, size_t len)
{
    for (size_t i = 0U; i < len; i++) {
        if (s_tx_len >= UART_STREAM_CHUNK_BYTES) {
            if (!stream_flush() || !stream_wait_idle()) {
                return false;
            }
        }
        s_tx_buf[s_tx_len] = (uint8_t)data[i];
        s_tx_len++;
    }
    return true;
}

/**
 * @brief 把无符号 16 位整数写成十进制字符串（不依赖 printf）。
 * @return 写出的字符数
 */
static size_t put_u16_dec(char *buf, uint16_t value)
{
    char digits[5];
    size_t count = 0U;

    do {
        digits[count] = (char)('0' + (value % 10U));
        count++;
        value = (uint16_t)(value / 10U);
    } while (value != 0U);

    for (size_t i = 0U; i < count; i++) {
        buf[i] = digits[count - 1U - i];
    }
    return count;
}

void uart_stream_init(void)
{
    s_tx_len = 0U;
    s_initialized = true;
}

bool uart_stream_send_frame(const acq_frame_t *frame)
{
    if ((frame == NULL) || (frame->ch1 == NULL) || (frame->ch2 == NULL)) {
        return false;
    }
    /* 只发完整帧：点数不符时明确失败，不静默截断、不发半帧。 */
    if (frame->count != ACQ_SAMPLES_PER_CHANNEL) {
        return false;
    }
    if (!s_initialized || !stream_usb_ready()) {
        return false;
    }
    /* 上一帧最后一块可能还在发，先等它发完才能复用缓冲。 */
    if (!stream_wait_idle()) {
        return false;
    }

    for (uint32_t i = 0U; i < frame->count; i++) {
        char line[UART_STREAM_LINE_MAX];
        size_t n = 0U;

        n += put_u16_dec(&line[n], frame->ch1[i]);
        line[n] = ',';
        n++;
        n += put_u16_dec(&line[n], frame->ch2[i]);
        line[n] = '\n';
        n++;

        if (!stream_write(line, n)) {
            s_tx_len = 0U;
            return false;
        }
    }

    return stream_flush();
}

void uart_stream_send_text(const char *text)
{
    if ((text == NULL) || !s_initialized || !stream_usb_ready()) {
        return;
    }
    if (!stream_wait_idle()) {
        return;
    }

    (void)stream_write(text, strlen(text));
    (void)stream_flush();
}
