/**
 * @file    ui.h
 * @brief   LCD 呈现：初始化、结果数值显示与状态文本。
 *
 * @note    显示层只消费 sa_result_t（单位 V / deg），单位换算（V → mV）在这里做，
 *          不改分析模块的输出单位。硬件是 2.0 寸 ST7789（320x240，SPI2 主机），
 *          驱动在 app/inc、app/src 下。
 */

#ifndef UI_H
#define UI_H

#include "signal_analysis.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 显示层初始化：复位屏幕、清屏、画静态标题。
 * @note  必须在 SPI2 初始化（MX_SPI2_Init）之后调用。
 */
void ui_init(void);

/**
 * @brief 显示一次测量结果。
 * @param[in] result 分析结果；两路 Vpp、两路直流偏置按 mV 显示，相位差按 deg 显示。
 * @note  结果非法（SA_INVALID_RESULT）时对应项显示为 "----"，不阻塞、不死循环。
 */
void ui_show_result(const sa_result_t *result);

/**
 * @brief 在底部状态行显示一行文本（如 "CAPTURE" / "ERROR"）。
 * @param[in] text 以 '\0' 结尾的 ASCII 文本
 */
void ui_show_text(const char *text);

#ifdef __cplusplus
}
#endif

#endif /* UI_H */
