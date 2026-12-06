/**
 * @file    host_link.h
 * @brief   板载 USB CDC 上的上位机命令通道。
 *
 * @note    协议为文本行（'\\n' 结尾，兼容 "\\r\\n"）：
 *
 *             主机 -> 设备：C 单次采集 / S 启动扫频 / R 输入电阻 / O 输出电阻 /
 *                          A 中止 / ? 状态 / V 版本
 *             设备 -> 主机：@OK C|S|R|O|A、@ERR <CODE>、@STATUS ...、@VERSION ...
 *
 *          所有控制应答都以 '@' 开头，不会与 uart_stream 的 "ch1,ch2" 波形行
 *          或扫频 CSV 混淆。接收在 USB 中断里只做环形缓冲拷贝；解析与应答
 *          全部在主循环完成，应答前会等上一帧 USB 数据发完（由
 *          uart_stream_send_text() 保证），不会插进波形 512 B 数据块中间。
 */

#ifndef HOST_LINK_H
#define HOST_LINK_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief host_link_poll() 解析出的一条完整命令。 */
typedef enum {
    NONE = 0, /*!< 没有完整命令行（含空行） */
    CAPTURE,  /*!< 'C' 单次采集 */
    SWEEP,    /*!< 'S' 启动扫频 */
    RIN,      /*!< 'R' 测量输入电阻 */
    ROUT,     /*!< 'O' 测量输出电阻 */
    ABORT,    /*!< 'A' 中止采集 / 扫频 / 电阻测量 */
    STATUS,   /*!< '?' 查询状态 */
    VERSION,  /*!< 'V' 查询版本 */
    UNKNOWN   /*!< 无法识别的命令或超长行 */
} host_link_command_t;

/**
 * @brief 复位接收环形缓冲与行解析状态。
 * @note  由 main 在 MX_USB_Device_Init() 之后调用；静态变量默认全 0，
 *        重复调用会丢弃尚未解析的接收数据。
 */
void host_link_init(void);

/**
 * @brief 接收一段 USB CDC 数据。
 * @param[in] data 接收缓冲
 * @param[in] len  字节数
 * @note  只做环形缓冲拷贝，可在 USB 接收中断里调用；不阻塞、不调用 HAL 延时。
 *        环形缓冲满时丢弃本次剩余字节，主循环会以 UNKNOWN 报告一次。
 */
void host_link_feed(const uint8_t *data, uint32_t len);

/**
 * @brief 取出一条完整命令。
 * @retval NONE    当前没有完整命令行（空行会被跳过）
 * @retval UNKNOWN 无法识别，或该行超过 64 字符被丢弃
 * @note  主循环调用；每次最多解析并返回一条命令，多条命令分多次取出。
 */
host_link_command_t host_link_poll(void);

/** @brief 发送 "@OK <command>\\n"；只能在主循环调用。 */
void host_link_send_ok(const char *command);

/** @brief 发送 "@ERR <code>\\n"；只能在主循环调用。 */
void host_link_send_error(const char *code);

/**
 * @brief 发送 "@STATUS state=<state>,mode=<mode>,points=<points>,target=<target>,
 *        cutoff_hz=<hz>,rin_ohm=<rin>,rout_ohm=<rout>,err=<code>\\n"。
 * @param[in] error 错误码 NONE / DDS / ACQ / TIMEOUT / SIGNAL / RANGE；NULL 当 NONE
 * @note  只能在主循环调用；数值全部按无符号十进制输出，不用 %f。
 */
void host_link_send_status(const char *state, const char *mode, uint32_t points,
                           uint32_t target, uint32_t cutoff_hz, uint32_t rin_ohm,
                           uint32_t rout_ohm, const char *error);

/** @brief 发送 "@VERSION <version>\\n"；只能在主循环调用。 */
void host_link_send_version(const char *version);

#ifdef __cplusplus
}
#endif

#endif /* HOST_LINK_H */
