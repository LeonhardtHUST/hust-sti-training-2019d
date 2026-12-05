/**
 * @file    uart_stream.h
 * @brief   把整帧采样数据经 USB CDC 输出给上位机（VOFA+ FireWater 文本）。
 *
 * @note    帧格式为每个采样点一行 "ch1,ch2\n"，一帧两通道各 800 点；
 *          发送走 USB CDC 虚拟串口，分块 + 超时，不会无限阻塞主循环。
 *          细节见 uart_stream.c 文件头注释。
 */

#ifndef UART_STREAM_H
#define UART_STREAM_H

#include <stdbool.h>

#include "acquisition.h"
#include "measurement.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 输出通道初始化。
 * @note  USB 设备本身由 CubeMX 生成的 MX_USB_Device_Init() 初始化，
 *        本函数只复位发送状态，须在 MX_USB_Device_Init() 之后调用。
 */
void uart_stream_init(void);

/**
 * @brief 输出一帧完整采样数据。
 * @param[in] frame 采样帧视图
 * @retval true  整帧已全部交给 USB CDC（最后一块可能仍在发送）
 * @retval false 参数非法 / 点数不是 ACQ_SAMPLES_PER_CHANNEL / USB 未连接 / 发送超时
 * @note  帧格式 "ch1,ch2\n"（VOFA+ FireWater），两通道各 800 点、共 1600 点。
 *        点数和 ACQ_SAMPLES_PER_CHANNEL 不符时直接失败，不静默截断、不发半帧。
 *        发送大约耗时 10~15 ms（USB FS，一帧约 8 KB 文本）。
 */
bool uart_stream_send_frame(const acq_frame_t *frame);

/**
 * @brief 输出一段调试文本（原样发送，不追加换行）。
 * @note  USB 未连接或发送超时时静默丢弃，不阻塞主循环。
 */
void uart_stream_send_text(const char *text);

/**
 * @brief 输出一次扫频结果 CSV。
 *
 * 格式：
 *   freq_hz,input_vpp_mv,output_vpp_mv,gain_db,phase_deg
 * 每点一行，末尾不额外发送空行。浮点格式化在模块内部转成整数，避免
 * newlib-nano 的 %f 依赖。
 *
 * @retval true  全部数据已交给 USB CDC（最后一块可能仍在发送）
 * @retval false USB 未连接 / 发送超时 / 参数非法
 */
bool uart_stream_send_sweep_csv(const measurement_point_t *points, uint32_t count);

#ifdef __cplusplus
}
#endif

#endif /* UART_STREAM_H */
