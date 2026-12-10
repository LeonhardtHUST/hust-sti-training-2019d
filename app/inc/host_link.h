/**
 * @file    host_link.h
 * @brief   板载 USB CDC 上的上位机命令通道。
 *
 * @note    协议为文本行（'\\n' 结尾，兼容 "\\r\\n"）：
 *
 *             主机 -> 设备：C 单次采集 / S 启动扫频 / R 输入电阻 / O 输出电阻 /
 *                          A 中止 / ? 状态 / V 版本 /
 *                          W <fmin> <fmax> <points> <settle_ms> 设置扫频参数 /
 *                          D <ms> 设置双击窗口 / T <0|1> 进入/退出按键测试 /
 *                          K <freq_hz> <asf> 保持 DDS CH0 输出（调试）
 *             设备 -> 主机：@OK C|S|R|O|A|W|D|T|K、@ERR <CODE>、@STATUS ...、
 *                          @CLICK ...、@VERSION ...
 *
 *          所有控制应答都以 '@' 开头，不会与 uart_stream 的 "ch1,ch2" 波形行
 *          或扫频 CSV 混淆。接收在 USB 中断里只做环形缓冲拷贝；解析与应答
 *          全部在主循环完成，应答前会等上一帧 USB 数据发完（由
 *          uart_stream_send_text() 保证），不会插进波形 512 B 数据块中间。
 */

#ifndef HOST_LINK_H
#define HOST_LINK_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief host_link_poll() 解析出的一条完整命令。 */
typedef enum {
    NONE = 0, /*!< 没有完整命令行（含空行） */
    CAPTURE,  /*!< 'C' 单次采集 */
    SWEEP,    /*!< 'S' 启动扫频 */
    LOOP,     /*!< 'L' 启动持续扫频，直到 'A' */
    RIN,      /*!< 'R' 测量输入电阻 */
    ROUT,     /*!< 'O' 测量输出电阻 */
    ABORT,    /*!< 'A' 中止采集 / 扫频 / 电阻测量 */
    STATUS,   /*!< '?' 查询状态 */
    VERSION,  /*!< 'V' 查询版本 */
    SWEEP_CONFIG, /*!< 'W <fmin> <fmax> <points> <settle_ms>' */
    DOUBLE_CLICK, /*!< 'D <ms>' 设置双击窗口 */
    CLICK_TEST,   /*!< 'T <0|1>' 进入/退出按键交互测试 */
    DIAGNOSE,     /*!< 'F' 启动一次自动故障诊断（RIN -> ROUT -> SWEEP） */
    DDS_HOLD,     /*!< 'K <freq_hz> <asf>' 保持 DDS CH0 输出（调试） */
    BAD_ARG,      /*!< 已知命令但参数数量或格式错误 */
    UNKNOWN       /*!< 无法识别的命令或超长行 */
} host_link_command_t;

/** @brief W 命令的参数（已解析为无符号整数）。 */
typedef struct {
    uint32_t f_min_hz;
    uint32_t f_max_hz;
    uint32_t points;
    uint32_t settle_ms;
} host_link_sweep_config_t;

/** @brief @STATUS 的完整内容；数值全部按无符号十进制输出。 */
typedef struct {
    const char *state;
    const char *mode;
    const char *error;
    uint32_t points;
    uint32_t target;
    uint32_t cutoff_hz;
    uint32_t rin_ohm;
    uint32_t rout_ohm;
    uint32_t f_min_hz;
    uint32_t f_max_hz;
    uint32_t config_points;
    uint32_t settle_ms;
    uint32_t double_click_ms;
    uint8_t click_test;
    uint8_t continuous; /*!< 1 = 持续扫频中 */
} host_link_status_t;

/** @brief @FAULT 的完整内容；dB 字段以 0.01 dB 为单位，避免 %f。 */
typedef struct {
    const char *code;
    const char *runner_up;
    uint8_t confidence;
    uint8_t runner_up_confidence;
    uint32_t flags;
    uint32_t rin_ohm;
    uint32_t rout_ohm;
    int32_t gain_mid_cdb;
    int32_t low_shape_cdb;
    int32_t hf_droop_cdb;
    uint32_t f_low_hz;
    uint32_t f_high_hz;
} host_link_fault_t;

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

/**
 * @brief 读取 host_link_poll() 最近一条命令的第 index 个无符号整数参数。
 * @retval false 没有参数、下标越界或该命令没有参数
 */
bool host_link_get_arg_u32(uint32_t index, uint32_t *value);

/** @brief 读取 W 命令的四个参数；仅当最近一条是 SWEEP_CONFIG 且格式正确。 */
bool host_link_get_sweep_config(host_link_sweep_config_t *config);

/** @brief 发送 "@OK <command>\\n"；只能在主循环调用。 */
void host_link_send_ok(const char *command);

/** @brief 发送 "@ERR <code>\\n"；只能在主循环调用。 */
void host_link_send_error(const char *code);

/**
 * @brief 发送完整的 @STATUS 行（含扫频配置、双击窗口与测试状态）。
 * @param[in] status 状态结构；字符串为 NULL 时用 UNKNOWN/NONE 兜底
 * @note  只能在主循环调用；数值全部按无符号十进制输出，不用 %f。
 */
void host_link_send_status(const host_link_status_t *status);

/**
 * @brief 发送按键测试事件 "@CLICK ms=...,thr=...,ok=...,n=...,first=...\\n"。
 * @param[in] interval_ms 与上一次短按的间隔；first=1 时可为 0
 * @param[in] threshold_ms 当前双击窗口
 * @param[in] ok 1 = 间隔落在窗口内
 * @param[in] count 测试模式内的短按次数
 * @param[in] first 1 = 本次是测试模式内的第一次短按
 */
void host_link_send_click(uint32_t interval_ms, uint32_t threshold_ms,
                          uint8_t ok, uint32_t count, uint8_t first);

/**
 * @brief 发送 "@FAULT code=...,conf=...,alt=...,..." 一行。
 * @param[in] fault 诊断结果；字符串为 NULL 时用 UNKNOWN 兜底
 * @note  只能在主循环调用；dB 字段按 0.01 dB 的整数输出。
 */
void host_link_send_fault(const host_link_fault_t *fault);

/** @brief 发送 "@VERSION <version>\\n"；只能在主循环调用。 */
void host_link_send_version(const char *version);

#ifdef __cplusplus
}
#endif

#endif /* HOST_LINK_H */
