/**
 * @file    ui.h
 * @brief   LCD 呈现：初始化、结果数值显示与状态文本。
 *
 * @note    显示层只消费 sa_result_t（单位 V / deg），单位换算（V → mV）在这里做，
 *          不改分析模块的输出单位。硬件是 1.8 寸 128x160 TFT
 *          （横屏 160x128，SPI2 主机，默认 ST7735S），驱动在 app/inc、app/src 下。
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

/**
 * @brief 显示扫频进度与当前频点。
 * @param[in] done    已完成点数
 * @param[in] total   总点数
 * @param[in] freq_hz 当前频点
 */
void ui_show_sweep_progress(uint32_t done, uint32_t total, uint32_t freq_hz);

/**
 * @brief 显示扫频摘要。
 * @param[in] mid_gain_db 中频增益（dB）
 * @param[in] cutoff_hz   -3 dB 截止频率；<= 0 表示未找到
 * @param[in] count       有效频点数
 */
void ui_show_sweep_summary(float mid_gain_db, float cutoff_hz, uint32_t count);

#ifdef __cplusplus
}
#endif

#endif /* UI_H */
