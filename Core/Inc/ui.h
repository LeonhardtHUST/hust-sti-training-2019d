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

#include "measurement.h"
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

/** @brief 回到普通首屏：标题、清空数值区、状态行显示 READY。 */
void ui_show_home(void);

/**
 * @brief 显示双击窗口交互测试页。
 * @param[in] threshold_ms 当前双击判定窗口
 * @param[in] interval_ms  与上一次短按的间隔；have_interval=false 时忽略
 * @param[in] have_interval 是否已有上一次短按可作为参考
 * @param[in] pass 本次间隔是否落在窗口内
 * @param[in] count 测试模式内的短按次数
 * @note  页面与上位机测试区实时同步；T 0 或长按 KEY1 退出。
 */
void ui_show_click_test(uint32_t threshold_ms, uint32_t interval_ms,
                        bool have_interval, bool pass, uint32_t count);

/** @brief 故障诊断页要显示的内容；字符串由调用方保证以 '\0' 结尾。 */
typedef struct {
    const char *label;
    const char *alt_label;
    uint8_t confidence;
    uint8_t alt_confidence;
    uint32_t rin_ohm;
    uint32_t rout_ohm;
    float gain_mid_db;
    float low_shape_db;
    float hf_droop_db;
    bool ambiguous;
    bool c1_unobservable;
} ui_fault_view_t;

/**
 * @brief 显示故障诊断页：故障码、置信度、次优候选与关键特征。
 * @param[in] view 诊断视图；NULL 时直接返回
 * @note  长按 KEY1 返回首屏；短按不触发采集。
 */
void ui_show_fault(const ui_fault_view_t *view);

/** @brief 当前是否处于故障诊断页。 */
bool ui_fault_active(void);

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

/**
 * @brief 显示错误页：标题、原因和最多五行排查提示。
 * @param[in] title 标题（如 "SWEEP ERROR"）
 * @param[in] reason 简要原因（如 "NO INPUT SIGNAL"）
 * @param[in] hint1 排查提示 1
 * @param[in] hint2 排查提示 2
 * @param[in] hint3 排查提示 3
 * @param[in] hint4 排查提示 4；可为空字符串
 * @param[in] hint5 排查提示 5；可为空字符串
 * @note  数值区整块清黑一次，底部状态行固定显示 "KEY1/C TO RETRY"。
 */
void ui_show_error(const char *title, const char *reason, const char *hint1,
                   const char *hint2, const char *hint3, const char *hint4,
                   const char *hint5);

/**
 * @brief 显示扫频 Bode 图（对数频率轴、dB 增益轴、原始折线与拟合曲线）。
 * @param[in] points 测量结果数组
 * @param[in] count  点数
 * @param[in] mid_gain_db 中频增益（dB）
 * @param[in] cutoff_hz   -3 dB 截止频率；<= 0 表示未找到
 * @retval true  已显示 Bode 页，后续短按可移动光标
 * @retval false 有效点不足，调用者应退回数值摘要页
 * @note  点数组会被复制到显示层；默认高亮原始折线，拟合曲线为暗淡色。
 *        之后通过 ui_bode_cursor_next() / ui_bode_toggle_highlight() 交互。
 */
bool ui_show_sweep_bode(const measurement_point_t *points, uint32_t count,
                        float mid_gain_db, float cutoff_hz);

/** @brief 当前是否处于 Bode 交互页。 */
bool ui_bode_active(void);

/**
 * @brief 光标移动到下一个有效频点，并刷新十字线与读数。
 * @note  仅在 ui_bode_active() 为 true 时有意义；到末尾后回到第一个点。
 */
void ui_bode_cursor_next(void);

/**
 * @brief 切换高亮曲线：原始测量折线 ↔ 拟合曲线。
 * @note  高亮曲线用亮色 2 px 绘制，另一条用暗淡色 1 px；仅在 Bode 页有效。
 */
void ui_bode_toggle_highlight(void);

/** @brief 退出 Bode 交互页（不主动清屏，后续页面会覆盖）。 */
void ui_bode_leave(void);

#ifdef __cplusplus
}
#endif

#endif /* UI_H */
