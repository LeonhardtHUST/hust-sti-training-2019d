/**
 * @file    ui.c
 * @brief   LCD 呈现：1.8 寸 128x160 TFT（横屏 160x128、SPI2）上的结果与状态。
 *
 * 版式（横屏 160x128，6x12 ASCII 字模，26 字符 x 10 行）：
 *     y=8    副标题 "电路特性测试仪"
 *     y=20   CH1 VPP: xxxx mV
 *     y=32   CH2 VPP: xxxx mV
 *     y=44   CH1  DC: xxxx mV
 *     y=56   CH2  DC: xxxx mV
 *     y=68   PHASE  : xxx.x deg
 *     y=80   GAIN   : +xx.x dB
 *     y=92   VPP DIFF / DC DIFF
 *     y=104  附加行
 *     y=116  状态行（KEY1 提示 / ui_show_text）
 *
 * 1.8 寸模组顶部约 8 px 被边框/可见区吃掉，所以整组内容从 y=8 起画；
 * 6x12 字模比 8x16 小半档，但每屏可多放两行、每行多放 6 个字符。
 *
 * 单位换算只在本文件发生：sa_result 的电压单位是 V，屏幕按 mV 显示（整数）。
 * 数值区只在切换页面时整块清黑一次；扫频进度在同一页内原地覆盖，
 * 避免每点刷新都闪一下黑屏。
 */

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "ui.h"

#include "bode_fit.h"
#include "lcd_st7789.h"

/** @brief 行缓冲：整行填充时一次发 width 个像素；本工程屏幕宽 160。 */
static uint16_t s_line_buffer[160];

/** @brief RGB565 帧缓冲：160x128，抗锯齿文字/曲线先画在这里再一次提交。 */
#define UI_FB_W 160U
#define UI_FB_H 128U
static uint16_t s_frame_buffer[UI_FB_W * UI_FB_H];

/** @brief 控制脚映射见 lcd_port.h；RST / CS 低有效，BLK 高有效，DC 高 = 数据。 */
static lcd_io s_lcd_io = {
    .spi = &hspi2,
    .rst = {LCD_RST_GPIO_Port, LCD_RST_Pin, false},
    .bl  = {LCD_BLK_GPIO_Port, LCD_BLK_Pin, false},
    .cs  = {LCD_CS_GPIO_Port,  LCD_CS_Pin,  false},
    .dc  = {LCD_DC_GPIO_Port,  LCD_DC_Pin,  false},
    .te  = {NULL, 0U, false},
};

static lcd s_lcd = {
    .io          = &s_lcd_io,
    .hw          = NULL,
    .line_buffer = s_line_buffer,
};

/** @brief ui_init() 是否已完成；未初始化时显示函数直接返回。 */
static bool s_ready;

/** @brief 当前扫频进度页是否已经清过屏，避免每点刷新都整块清黑。 */
static bool s_sweep_progress_ready;

/** @brief Bode 页状态：有效点、光标、拟合结果与当前高亮曲线。 */
static bool     s_bode_active;
/** @brief 故障诊断页激活标志；长按 KEY1 回首页。 */
static bool     s_fault_active;
static bool     s_bode_highlight_fit; /* false = 原始折线高亮，true = 拟合曲线高亮 */
static uint32_t s_bode_count;
static uint32_t s_bode_cursor;
static uint32_t s_bode_freq_hz[MEASUREMENT_MAX_POINTS];
static float    s_bode_gain_db[MEASUREMENT_MAX_POINTS];
static float    s_bode_log_f[MEASUREMENT_MAX_POINTS];
static float    s_bode_fit_db[MEASUREMENT_MAX_POINTS];
static float    s_bode_min_log_f;
static float    s_bode_max_log_f;
static float    s_bode_top_db;
static float    s_bode_bottom_db;
static float    s_bode_mid_gain_db;
static float    s_bode_cutoff_hz;

/** @brief 版式常量：6x12 字模，26 列 × 10 行（顶部 8 px 不可见）。 */
#define UI_VALUE_X      0U
#define UI_VALUE_Y0     20U
#define UI_VALUE_DY     12U
#define UI_STATUS_Y     116U
#define UI_VALUE_LAST_Y (UI_STATUS_Y - 1U)

/** @brief Bode 页版式：左侧留 3 字符给 dB 标尺，右侧留 2 px 边距。 */
#define UI_BODE_TITLE_Y   8U
#define UI_BODE_X0        22U
#define UI_BODE_X1        157U
#define UI_BODE_Y0        20U
#define UI_BODE_Y1        79U
#define UI_BODE_READ_X    0U
#define UI_BODE_READ_Y    92U
#define UI_BODE_SUMMARY_Y 104U
#define UI_BODE_HINT_Y    116U

/** @brief Bode 曲线配色：高亮 2 px，暗淡 1 px，切换时交换两者。 */
#define UI_BODE_COLOR_RAW_HL   GREEN
#define UI_BODE_COLOR_RAW_DIM  0x05E0U /* 约 37% 亮度绿，保留走向但不抢眼 */
#define UI_BODE_COLOR_FIT_HL   LIGHTBLUE
#define UI_BODE_COLOR_FIT_DIM  0x4D7FU /* 暗青蓝，和绿色原始线/蓝色阈值线区分 */

/** @brief 正常页面的顶部副标题；Bode / 错误页会用自己的标题覆盖。 */
static void ui_draw_header(void)
{
    lcd_fill(&s_lcd, 0U, 8U, (uint16_t)(s_lcd.hw->width - 1U), 19U, BLACK);
    lcd_set_font(&s_lcd, FONT_UI_TEXT, YELLOW, BLACK);
    lcd_show_text(&s_lcd, UI_VALUE_X, 8U, "电路特性测试仪");
}

/** @brief 清空标题行；新字体按实际字宽落笔，不再自动刷满 26 列。 */
static void ui_clear_title_line(void)
{
    lcd_fill(&s_lcd, 0U, 8U, (uint16_t)(s_lcd.hw->width - 1U), 19U, BLACK);
}

/** @brief 清空底部状态/提示行，避免切换页面时残留上一页的长中文。 */
static void ui_clear_status_line(void)
{
    lcd_fill(&s_lcd, 0U, UI_STATUS_Y,
             (uint16_t)(s_lcd.hw->width - 1U),
             (uint16_t)(s_lcd.hw->height - 1U), BLACK);
}

/** @brief 清空 y=20..115 的数值区，避免短行覆盖长行后留下残字。 */
static void ui_clear_values(void)
{
    lcd_fill(&s_lcd, 0U, UI_VALUE_Y0, (uint16_t)(s_lcd.hw->width - 1U), UI_VALUE_LAST_Y,
             BLACK);
}

/**
 * @brief 显示一项电压（输入 V，屏幕 mV，整数）。
 * @param y     行坐标
 * @param label 定宽标签（形如 "CH1 VPP:"）
 * @param volts 电压；扫频保留方向
 */
static void ui_show_mv(uint16_t y, const char *label, float volts)
{
    if (!(volts >= 0.0f)) {
        /* SA_INVALID_RESULT 是负值；NaN 也走这里。合法的 Vpp / 直流偏置都不会为负。 */
        lcd_print(&s_lcd, UI_VALUE_X, y, "%-9s%6s %-3s", label, "----", "mV");
        return;
    }

    int mv = (int)((volts * 1000.0f) + 0.5f);
    lcd_print(&s_lcd, UI_VALUE_X, y, "%-9s%6d %-3s", label, mv, "mV");
}

/** @brief 显示带符号的电压差（CH2 - CH1），单位 mV。 */
static void ui_show_signed_mv(uint16_t y, const char *label, float volts)
{
    if (!isfinite(volts) || (fabsf(volts) > 100000.0f)) {
        lcd_print(&s_lcd, UI_VALUE_X, y, "%-9s%6s %-3s", label, "----", "mV");
        return;
    }

    const int mv = (int)lroundf(volts * 1000.0f);
    lcd_print(&s_lcd, UI_VALUE_X, y, "%-9s%+6d %-3s", label, mv, "mV");
}

/** @brief 显示 CH2/CH1 的增益 dB；任一路非法时显示 ----。 */
static void ui_show_gain(uint16_t y, float input_vpp, float output_vpp)
{
    if (!(input_vpp > 0.0f) || !isfinite(output_vpp) || (output_vpp < 0.0f)) {
        lcd_print(&s_lcd, UI_VALUE_X, y, "%-9s%6s %-3s", "GAIN   :", "----", "dB");
        return;
    }

    const float gain_db =
        (output_vpp > 0.0f) ? (20.0f * log10f(output_vpp / input_vpp)) : -120.0f;
    if (!isfinite(gain_db)) {
        lcd_print(&s_lcd, UI_VALUE_X, y, "%-9s%6s %-3s", "GAIN   :", "----", "dB");
        return;
    }

    const uint32_t gain10 = (uint32_t)lroundf(fabsf(gain_db) * 10.0f);
    char value[16];
    (void)snprintf(value, sizeof(value), "%s%lu.%lu",
                   (gain_db < 0.0f) ? "-" : "+",
                   (unsigned long)(gain10 / 10U),
                   (unsigned long)(gain10 % 10U));
    lcd_print(&s_lcd, UI_VALUE_X, y, "%-9s%6s %-3s", "GAIN   :", value, "dB");
}

/** @brief 相位文本：123.4 / ----；用于结果页和扫频进度页。 */
static void ui_format_phase(float deg, char *buffer, size_t size)
{
    if (!isfinite(deg) || fabsf(deg) > 180.0f) {
        (void)snprintf(buffer, size, "----");
        return;
    }

    int deg10 = (int)lroundf(fabsf(deg) * 10.0f);
    if (deg10 > 1800) {
        deg10 = 1800;
    }
    (void)snprintf(buffer, size, "%s%d.%d", deg < 0.0f ? "-" : "", deg10 / 10, deg10 % 10);
}

/**
 * @brief 显示相位差（输入 deg，屏幕保留 1 位小数）。
 * @param y   行坐标
 * @param deg 相位差大小；扫频保留方向
 */
static void ui_show_phase(uint16_t y, float deg)
{
    char phase[16];
    ui_format_phase(deg, phase, sizeof(phase));
    lcd_print(&s_lcd, UI_VALUE_X, y, "%-9s%6s %-3s", "PHASE  :", phase, "deg");
}

/* ------------------------------------------------------------------------- */
/* Bode 页：对数频率轴 + dB 增益轴 + 原始折线 + 淡色局部二次拟合曲线。       */
/* ------------------------------------------------------------------------- */

/** @brief 只接受能画进图里的有效测量点。 */
static bool ui_bode_point_valid(const measurement_point_t *point)
{
    return (point != NULL) && (point->freq_hz > 0U) &&
           isfinite(point->gain_db) && (point->gain_db > -110.0f) &&
           (point->gain_db < 110.0f);
}

/** @brief 紧凑频率文本：999Hz / 1.23k / 12.3k / 100k，最长 5 字符。 */
static void ui_bode_format_freq(uint32_t hz, char *buffer, size_t size)
{
    if (hz == 1000000U) {
        (void)snprintf(buffer, size, "1MHz");
        return;
    }

    if (hz < 1000U) {
        (void)snprintf(buffer, size, "%luHz", (unsigned long)hz);
    } else if (hz < 10000U) {
        (void)snprintf(buffer, size, "%lu.%02luk", (unsigned long)(hz / 1000U),
                       (unsigned long)((hz % 1000U) / 10U));
    } else if (hz < 100000U) {
        (void)snprintf(buffer, size, "%lu.%luk", (unsigned long)(hz / 1000U),
                       (unsigned long)((hz % 1000U) / 100U));
    } else {
        (void)snprintf(buffer, size, "%luk",
                       (unsigned long)((hz + 500U) / 1000U));
    }
}

/** @brief 带符号的 1 位小数增益文本，最长 5 字符（含 -99.9）。 */
static void ui_bode_format_gain(float gain, char *buffer, size_t size)
{
    if (!isfinite(gain) || (gain <= -110.0f)) {
        (void)snprintf(buffer, size, "----");
        return;
    }

    uint32_t gain10 = (uint32_t)lroundf(fabsf(gain) * 10.0f);
    if (gain10 > 999U) {
        gain10 = 999U;
    }
    (void)snprintf(buffer, size, "%s%lu.%lu", (gain < 0.0f) ? "-" : "+",
                   (unsigned long)(gain10 / 10U), (unsigned long)(gain10 % 10U));
}

/** @brief log10(f) → 屏幕 x；超出范围时夹到绘图区边界。 */
static uint16_t ui_bode_x_for_freq(uint32_t hz)
{
    const float span = s_bode_max_log_f - s_bode_min_log_f;
    if (!(span > 0.0f) || (hz == 0U)) {
        return (uint16_t)((UI_BODE_X0 + UI_BODE_X1) / 2U);
    }

    float t = (log10f((float)hz) - s_bode_min_log_f) / span;
    if (t < 0.0f) {
        t = 0.0f;
    } else if (t > 1.0f) {
        t = 1.0f;
    }
    return (uint16_t)lroundf((float)UI_BODE_X0 +
                             (t * (float)(UI_BODE_X1 - UI_BODE_X0)));
}

/** @brief dB → 屏幕 y；自动量程之外夹到上下边界。 */
static uint16_t ui_bode_y_for_gain(float gain)
{
    const float span = s_bode_top_db - s_bode_bottom_db;
    if (!(span > 0.0f)) {
        return (uint16_t)((UI_BODE_Y0 + UI_BODE_Y1) / 2U);
    }

    float t = (s_bode_top_db - gain) / span;
    if (t < 0.0f) {
        t = 0.0f;
    } else if (t > 1.0f) {
        t = 1.0f;
    }
    return (uint16_t)lroundf((float)UI_BODE_Y0 +
                             (t * (float)(UI_BODE_Y1 - UI_BODE_Y0)));
}

/** @brief 自动 dB 量程：至少 24 dB，按 6 dB 取整并留 3 dB 余量。 */
static void ui_bode_compute_range(float min_gain, float max_gain)
{
    float top = ceilf((max_gain + 3.0f) / 6.0f) * 6.0f;
    float bottom = floorf((min_gain - 3.0f) / 6.0f) * 6.0f;

    if ((top - bottom) < 24.0f) {
        const float center = 0.5f * (top + bottom);
        top = center + 12.0f;
        bottom = center - 12.0f;
    }

    if (top > 60.0f) {
        top = 60.0f;
        bottom = top - 24.0f;
    }
    if (bottom < -96.0f) {
        bottom = -96.0f;
        top = bottom + 24.0f;
    }

    s_bode_top_db = top;
    s_bode_bottom_db = bottom;
}

/** @brief 画一条由所有有效点组成的折线；thickness=2 时向下加粗 1 px。
 *  @param smooth true = 拟合曲线，使用 Wu 抗锯齿；false = 原始折线，硬边。 */
static void ui_bode_draw_polyline(const float *values, uint16_t color,
                                  uint8_t thickness, bool smooth)
{
    bool started = false;
    uint16_t previous_x = 0U;
    uint16_t previous_y = 0U;
    uint16_t previous_y2 = 0U;

    for (uint32_t index = 0U; index < s_bode_count; index++) {
        if (!isfinite(values[index])) {
            started = false;
            continue;
        }

        const uint16_t x = ui_bode_x_for_freq(s_bode_freq_hz[index]);
        const uint16_t y = ui_bode_y_for_gain(values[index]);
        const uint16_t y2 = (y < UI_BODE_Y1) ? (uint16_t)(y + 1U) : y;
        if (started) {
            if (smooth) {
                lcd_draw_line_aa(&s_lcd, previous_x, previous_y, x, y, color);
                if (thickness > 1U) {
                    lcd_draw_line_aa(&s_lcd, previous_x, previous_y2, x, y2, color);
                }
            } else {
                lcd_draw_line(&s_lcd, previous_x, previous_y, x, y, color);
                if (thickness > 1U) {
                    lcd_draw_line(&s_lcd, previous_x, previous_y2, x, y2, color);
                }
            }
        }
        previous_x = x;
        previous_y = y;
        previous_y2 = y2;
        started = true;
    }
}

/** @brief 重画绘图区：网格、坐标轴、−3 dB 线、截止频率、拟合线和原始线。 */
static void ui_bode_draw_plot(void)
{
    lcd_begin_batch(&s_lcd);
    lcd_fill(&s_lcd, UI_BODE_X0, UI_BODE_Y0, UI_BODE_X1, UI_BODE_Y1, BLACK);

    /* 5 条水平网格线，对应 4 个等分 dB 区间。 */
    for (uint32_t step = 0U; step <= 4U; step++) {
        const uint16_t y = (uint16_t)(UI_BODE_Y0 +
                                      ((UI_BODE_Y1 - UI_BODE_Y0) * step) / 4U);
        lcd_fill(&s_lcd, UI_BODE_X0, y, UI_BODE_X1, y,
                 ((step == 0U) || (step == 4U)) ? LGRAY : GRAY);
    }

    /* 每个十倍频程画一条竖线，帮助读对数频率轴。 */
    const int first_decade = (int)ceilf(s_bode_min_log_f);
    const int last_decade = (int)floorf(s_bode_max_log_f);
    for (int exponent = first_decade; exponent <= last_decade; exponent++) {
        const float frequency = powf(10.0f, (float)exponent);
        if (!isfinite(frequency) || (frequency > 1.0e7f)) {
            break;
        }
        const uint16_t x = ui_bode_x_for_freq((uint32_t)lroundf(frequency));
        lcd_fill(&s_lcd, x, UI_BODE_Y0, x, UI_BODE_Y1, GRAY);
    }

    /* 坐标轴。 */
    lcd_fill(&s_lcd, UI_BODE_X0, UI_BODE_Y0, UI_BODE_X0, UI_BODE_Y1, LGRAY);
    lcd_fill(&s_lcd, UI_BODE_X0, UI_BODE_Y1, UI_BODE_X1, UI_BODE_Y1, LGRAY);

    /* −3 dB 阈值：点线，避免和曲线混淆。 */
    if (isfinite(s_bode_mid_gain_db) && (s_bode_mid_gain_db > -100.0f)) {
        const float threshold = s_bode_mid_gain_db - 3.0f;
        if ((threshold <= s_bode_top_db) && (threshold >= s_bode_bottom_db)) {
            const uint16_t y = ui_bode_y_for_gain(threshold);
            for (uint16_t x = UI_BODE_X0; x <= UI_BODE_X1; x = (uint16_t)(x + 4U)) {
                const uint16_t x2 =
                    (x < UI_BODE_X1) ? (uint16_t)(x + 1U) : x;
                lcd_fill(&s_lcd, x, y, x2, y, GRAYBLUE);
            }
        }
    }

    /* 截止频率：黄色点线。 */
    if (isfinite(s_bode_cutoff_hz) && (s_bode_cutoff_hz > 0.0f) &&
        (log10f(s_bode_cutoff_hz) >= s_bode_min_log_f) &&
        (log10f(s_bode_cutoff_hz) <= s_bode_max_log_f)) {
        const uint16_t x = ui_bode_x_for_freq((uint32_t)lroundf(s_bode_cutoff_hz));
        for (uint16_t y = UI_BODE_Y0; y <= UI_BODE_Y1; y = (uint16_t)(y + 4U)) {
            const uint16_t y2 =
                (y < UI_BODE_Y1) ? (uint16_t)(y + 1U) : y;
            lcd_fill(&s_lcd, x, y, x, y2, YELLOW);
        }
    }

    /* 先画暗淡曲线，再画高亮曲线：重叠时高亮线压在上面。
     * 默认高亮原始测量折线；长按切换后改为高亮拟合曲线。 */
    if (s_bode_highlight_fit) {
        ui_bode_draw_polyline(s_bode_gain_db, UI_BODE_COLOR_RAW_DIM, 1U, false);
        ui_bode_draw_polyline(s_bode_fit_db, UI_BODE_COLOR_FIT_HL, 2U, true);
    } else {
        ui_bode_draw_polyline(s_bode_fit_db, UI_BODE_COLOR_FIT_DIM, 1U, true);
        ui_bode_draw_polyline(s_bode_gain_db, UI_BODE_COLOR_RAW_HL, 2U, false);
    }

    /* 红色光标竖线与 5×5 方块。 */
    const uint16_t cursor_x = ui_bode_x_for_freq(s_bode_freq_hz[s_bode_cursor]);
    const uint16_t cursor_y = ui_bode_y_for_gain(s_bode_gain_db[s_bode_cursor]);
    lcd_fill(&s_lcd, cursor_x, UI_BODE_Y0, cursor_x, UI_BODE_Y1, RED);

    const uint16_t marker_x0 = (cursor_x >= 2U) ? (uint16_t)(cursor_x - 2U) : cursor_x;
    const uint16_t marker_x1 =
        (cursor_x + 2U <= UI_BODE_X1) ? (uint16_t)(cursor_x + 2U) : cursor_x;
    const uint16_t marker_y0 = (cursor_y >= 2U) ? (uint16_t)(cursor_y - 2U) : cursor_y;
    const uint16_t marker_y1 =
        (cursor_y + 2U <= UI_BODE_Y1) ? (uint16_t)(cursor_y + 2U) : cursor_y;
    lcd_fill(&s_lcd, marker_x0, marker_y0, marker_x1, marker_y1, RED);
    lcd_end_batch(&s_lcd);
}

/** @brief 光标读数行：频点、原始增益、拟合增益。 */
static void ui_bode_draw_readout(void)
{
    char frequency[16];
    char gain[16];
    char fitted[16];
    ui_bode_format_freq(s_bode_freq_hz[s_bode_cursor], frequency, sizeof(frequency));
    ui_bode_format_gain(s_bode_gain_db[s_bode_cursor], gain, sizeof(gain));
    ui_bode_format_gain(s_bode_fit_db[s_bode_cursor], fitted, sizeof(fitted));

    lcd_set_font(&s_lcd, FONT_UI_MONO, WHITE, BLACK);
    lcd_print(&s_lcd, UI_BODE_READ_X, UI_BODE_READ_Y, "频%-5s 增%-5s 拟%-5s",
              frequency, gain, fitted);
}

/** @brief 底部摘要：1 kHz 增益、上限频率和点数。 */
static void ui_bode_draw_summary(void)
{
    char gain[16];
    char frequency[16];

    ui_bode_format_gain(s_bode_mid_gain_db, gain, sizeof(gain));
    if (isfinite(s_bode_cutoff_hz) && (s_bode_cutoff_hz > 0.0f)) {
        ui_bode_format_freq((uint32_t)lroundf(s_bode_cutoff_hz), frequency,
                            sizeof(frequency));
    } else {
        (void)snprintf(frequency, sizeof(frequency), "----");
    }

    char summary[64];
    (void)snprintf(summary, sizeof(summary), "1k:%-5s fH:%-5s N%lu", gain,
                   frequency, (unsigned long)s_bode_count);

    lcd_set_font(&s_lcd, FONT_UI_MONO, YELLOW, BLACK);
    lcd_print(&s_lcd, UI_VALUE_X, UI_BODE_SUMMARY_Y, "%s", summary);
}

/** @brief 标题行：点数 + 当前高亮曲线，切换高亮时只重画这一行。 */
static void ui_bode_draw_title(void)
{
    char title[40];
    (void)snprintf(title, sizeof(title), "波特图 %lu点 %s",
                   (unsigned long)s_bode_count, s_bode_highlight_fit ? "拟合" : "原始");

    ui_clear_title_line();
    lcd_set_font(&s_lcd, FONT_UI_TEXT, YELLOW, BLACK);
    lcd_show_text(&s_lcd, UI_VALUE_X, UI_BODE_TITLE_Y, title);
}

/** @brief 首次进入 Bode 页：标题、三段 dB 标尺、绘图区、读数、摘要和按键提示。 */
static void ui_bode_render_all(void)
{
    ui_bode_draw_title();

    lcd_set_font(&s_lcd, FONT_UI_MONO, LGRAY, BLACK);
    lcd_print(&s_lcd, 0U, UI_BODE_Y0, "%+3d", (int)lroundf(s_bode_top_db));
    lcd_print(&s_lcd, 0U, 44U, "%+3d",
              (int)lroundf(0.5f * (s_bode_top_db + s_bode_bottom_db)));
    lcd_print(&s_lcd, 0U, 68U, "%+3d", (int)lroundf(s_bode_bottom_db));

    ui_bode_draw_plot();
    /* 两端标出实际扫频范围，跨过中频且空间足够时再标 1 kHz。 */
    char left[16], right[16];
    ui_bode_format_freq(s_bode_freq_hz[0], left, sizeof(left));
    ui_bode_format_freq(s_bode_freq_hz[s_bode_count - 1U], right, sizeof(right));
    lcd_set_font(&s_lcd, FONT_UI_MONO, LGRAY, BLACK);
    lcd_print(&s_lcd, UI_BODE_X0, 80U, "%s", left);
    lcd_print(&s_lcd, UI_BODE_X1 - 29U, 80U, "%5s", right);
    const uint16_t mid_x = ui_bode_x_for_freq(1000U);
    if (mid_x > UI_BODE_X0 + 40U && mid_x < UI_BODE_X1 - 40U) {
        lcd_print(&s_lcd, mid_x - 6U, 80U, "1k");
    }
    ui_bode_draw_readout();
    ui_bode_draw_summary();

    lcd_set_font(&s_lcd, FONT_UI_TEXT, LGRAY, BLACK);
    ui_clear_status_line();
    lcd_show_text(&s_lcd, UI_VALUE_X, UI_BODE_HINT_Y,
                  "短按下点 长按切换 双击退出");
}

/** @brief 光标移动：只重画绘图区和读数行，标题/摘要保持不动。 */
static void ui_bode_render_move(void)
{
    ui_bode_draw_plot();
    ui_bode_draw_readout();
}

bool ui_show_sweep_bode(const measurement_point_t *points, uint32_t count,
                        float mid_gain_db, float cutoff_hz)
{
    if (!s_ready || (points == NULL) || (count < 2U)) {
        return false;
    }

    uint32_t valid = 0U;
    float min_log_f = 0.0f;
    float max_log_f = 0.0f;
    float min_gain = 0.0f;
    float max_gain = 0.0f;

    for (uint32_t index = 0U; (index < count) && (valid < MEASUREMENT_MAX_POINTS);
         index++) {
        const measurement_point_t *point = &points[index];
        if (!ui_bode_point_valid(point)) {
            continue;
        }

        const float log_f = log10f((float)point->freq_hz);
        if (!isfinite(log_f)) {
            continue;
        }

        s_bode_freq_hz[valid] = point->freq_hz;
        s_bode_gain_db[valid] = point->gain_db;
        s_bode_log_f[valid] = log_f;

        if (valid == 0U) {
            min_log_f = log_f;
            max_log_f = log_f;
            min_gain = point->gain_db;
            max_gain = point->gain_db;
        } else {
            if (log_f < min_log_f) {
                min_log_f = log_f;
            }
            if (log_f > max_log_f) {
                max_log_f = log_f;
            }
            if (point->gain_db < min_gain) {
                min_gain = point->gain_db;
            }
            if (point->gain_db > max_gain) {
                max_gain = point->gain_db;
            }
        }
        valid++;
    }

    if (valid < 2U) {
        return false;
    }

    s_bode_count = valid;
    s_bode_min_log_f = min_log_f;
    s_bode_max_log_f = max_log_f;
    s_bode_mid_gain_db = mid_gain_db;
    s_bode_cutoff_hz = cutoff_hz;
    ui_bode_compute_range(min_gain, max_gain);

    const uint32_t used_span =
        bode_fit_smooth(s_bode_log_f, s_bode_gain_db, s_bode_count,
                        BODE_FIT_DEFAULT_SPAN, 1U, s_bode_fit_db);
    if (used_span == 0U) {
        for (uint32_t index = 0U; index < s_bode_count; index++) {
            s_bode_fit_db[index] = s_bode_gain_db[index];
        }
    }

    /* 光标默认落在中频增益最大的点，便于一进入页面就看到有意义的读数。 */
    s_bode_cursor = 0U;
    for (uint32_t index = 1U; index < s_bode_count; index++) {
        if (s_bode_gain_db[index] > s_bode_gain_db[s_bode_cursor]) {
            s_bode_cursor = index;
        }
    }

    ui_clear_values();
    s_sweep_progress_ready = false;
    s_bode_active = true;
    s_bode_highlight_fit = false; /* 每次进入 Bode 页默认高亮原始测量折线 */
    ui_bode_render_all();
    return true;
}

bool ui_bode_active(void)
{
    return s_bode_active;
}

void ui_bode_cursor_next(void)
{
    if (!s_bode_active || (s_bode_count < 2U)) {
        return;
    }

    s_bode_cursor = (s_bode_cursor + 1U) % s_bode_count;
    ui_bode_render_move();
}

void ui_bode_toggle_highlight(void)
{
    if (!s_bode_active || (s_bode_count < 2U)) {
        return;
    }

    s_bode_highlight_fit = !s_bode_highlight_fit;
    ui_bode_draw_title();
    ui_bode_draw_plot();
}

void ui_bode_leave(void)
{
    s_bode_active = false;
    s_fault_active = false;
}

void ui_init(void)
{
    lcd_init_dev(&s_lcd, LCD_1_80_INCH, LCD_ROTATE_90);
    lcd_set_frame_buffer(&s_lcd, s_frame_buffer);
    lcd_clear(&s_lcd, BLACK);

    /* 顶部约 8 px 被边框遮住：从 y=8 起画，第一行不切字。 */
    ui_draw_header();

    lcd_set_font(&s_lcd, FONT_UI_MONO, LGRAY, BLACK);
    lcd_print(&s_lcd, UI_VALUE_X, UI_STATUS_Y, "%-26.26s",
              "短按采集 长按扫频");

    lcd_set_font(&s_lcd, FONT_UI_MONO, WHITE, BLACK);
    s_sweep_progress_ready = false;
    s_ready = true;
    lcd_present(&s_lcd);
}

void ui_show_result(const sa_result_t *result)
{
    if (!s_ready || (result == NULL)) {
        return;
    }

    ui_bode_leave();
    s_fault_active = false;
    ui_clear_values();
    ui_draw_header();
    s_sweep_progress_ready = false;
    lcd_set_font(&s_lcd, FONT_UI_MONO, WHITE, BLACK);

    /* USER CODE BEGIN AdcChannelLabels */
    ui_show_mv(UI_VALUE_Y0, "ADC CH1 VPP:", result->channel[0].vpp);
    ui_show_mv((uint16_t)(UI_VALUE_Y0 + UI_VALUE_DY), "ADC CH2 VPP:", result->channel[1].vpp);
    ui_show_mv((uint16_t)(UI_VALUE_Y0 + (2U * UI_VALUE_DY)), "ADC CH1  DC:", result->channel[0].dc_offset);
    ui_show_mv((uint16_t)(UI_VALUE_Y0 + (3U * UI_VALUE_DY)), "ADC CH2  DC:", result->channel[1].dc_offset);
    /* USER CODE END AdcChannelLabels */
    ui_show_phase((uint16_t)(UI_VALUE_Y0 + (4U * UI_VALUE_DY)), result->phase_deg);
    ui_show_gain((uint16_t)(UI_VALUE_Y0 + (5U * UI_VALUE_DY)),
                 result->channel[0].vpp, result->channel[1].vpp);
    ui_show_signed_mv((uint16_t)(UI_VALUE_Y0 + (6U * UI_VALUE_DY)), "VPP DIFF:",
                      result->channel[1].vpp - result->channel[0].vpp);
    ui_show_signed_mv((uint16_t)(UI_VALUE_Y0 + (7U * UI_VALUE_DY)), "DC  DIFF:",
                      result->channel[1].dc_offset - result->channel[0].dc_offset);

    lcd_set_font(&s_lcd, FONT_UI_MONO, YELLOW, BLACK);
    ui_clear_status_line();
    lcd_print(&s_lcd, UI_VALUE_X, UI_STATUS_Y, "%-26.26s", "采集完成");
}

void ui_show_text(const char *text)
{
    if (!s_ready || (text == NULL)) {
        return;
    }

    lcd_set_font(&s_lcd, FONT_UI_MONO, YELLOW, BLACK);
    ui_clear_status_line();
    lcd_print(&s_lcd, UI_VALUE_X, UI_STATUS_Y, "%-26.26s", text);
}

void ui_show_home(void)
{
    if (!s_ready) {
        return;
    }

    ui_bode_leave();
    s_fault_active = false;
    ui_clear_values();
    ui_draw_header();
    s_sweep_progress_ready = false;

    lcd_set_font(&s_lcd, FONT_UI_MONO, YELLOW, BLACK);
    ui_clear_status_line();
    lcd_print(&s_lcd, UI_VALUE_X, UI_STATUS_Y, "%-26.26s", "就绪");
}

void ui_show_click_test(uint32_t threshold_ms, uint32_t interval_ms,
                        bool have_interval, bool pass, uint32_t count)
{
    if (!s_ready) {
        return;
    }

    ui_bode_leave();
    s_fault_active = false;
    ui_clear_values();
    ui_clear_title_line();
    s_sweep_progress_ready = false;

    lcd_set_font(&s_lcd, FONT_UI_TEXT, YELLOW, BLACK);
    lcd_show_text(&s_lcd, UI_VALUE_X, 8U, "双击测试");

    lcd_set_font(&s_lcd, FONT_UI_MONO, WHITE, BLACK);
    lcd_print(&s_lcd, UI_VALUE_X, UI_VALUE_Y0, "阈值: %lu ms",
              (unsigned long)threshold_ms);
    if (have_interval) {
        lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + UI_VALUE_DY),
                  "上次: %lu ms", (unsigned long)interval_ms);
    } else {
        lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + UI_VALUE_DY),
                  "上次: ----");
    }

    lcd_set_font(&s_lcd, FONT_UI_MONO, pass ? GREEN : (have_interval ? RED : LGRAY),
                 BLACK);
    lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + (2U * UI_VALUE_DY)),
              "结果: %s", !have_interval ? "等待第二下" : (pass ? "通过" : "太慢"));

    lcd_set_font(&s_lcd, FONT_UI_MONO, WHITE, BLACK);
    lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + (3U * UI_VALUE_DY)),
              "次数: %lu", (unsigned long)count);

    lcd_set_font(&s_lcd, FONT_UI_MONO, LGRAY, BLACK);
    lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + (4U * UI_VALUE_DY)),
              "上位机: D/T 命令");
    lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + (5U * UI_VALUE_DY)),
              "长按退出");
    lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + (6U * UI_VALUE_DY)),
              "短按测间隔");
    lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + (7U * UI_VALUE_DY)),
              "屏与上位机同步");

    lcd_set_font(&s_lcd, FONT_UI_MONO, YELLOW, BLACK);
    ui_clear_status_line();
    lcd_print(&s_lcd, UI_VALUE_X, UI_STATUS_Y, "%-26.26s", "测试模式");
}

/** @brief 把 0.01 dB 整数格式化成 "-51.88" 这样的文本。 */
static void ui_format_cdb(char *buffer, size_t size, int32_t cdb)
{
    const char *sign = (cdb < 0) ? "-" : "";
    const int32_t magnitude = (cdb < 0) ? -cdb : cdb;
    (void)snprintf(buffer, size, "%s%ld.%02ld", sign,
                   (long)(magnitude / 100), (long)(magnitude % 100));
}

void ui_show_fault(const ui_fault_view_t *view)
{
    if (!s_ready || (view == NULL)) {
        return;
    }

    ui_bode_leave();
    s_fault_active = false;
    ui_clear_values();
    ui_clear_title_line();
    s_sweep_progress_ready = false;
    lcd_begin_batch(&s_lcd);

    lcd_set_font(&s_lcd, FONT_UI_TEXT, YELLOW, BLACK);
    lcd_show_text(&s_lcd, UI_VALUE_X, 8U, "故障诊断");

    const char *label = (view->label != NULL) ? view->label : "证据不足";
    lcd_set_font(&s_lcd, FONT_UI_TEXT, WHITE, BLACK);
    lcd_show_text(&s_lcd, UI_VALUE_X, UI_VALUE_Y0, label);

    lcd_set_font(&s_lcd, FONT_UI_MONO, LGRAY, BLACK);
    lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + UI_VALUE_DY),
              "置信度 %3u%%  次优 %3u%%", (unsigned)view->confidence,
              (unsigned)view->alt_confidence);

    lcd_set_font(&s_lcd, FONT_UI_MONO, WHITE, BLACK);
    /* USER CODE BEGIN DiagnosticRoutDisplay */
    char rout[12] = "--";
    if (view->rout_ohm != 0U) {
        (void)snprintf(rout, sizeof(rout), "%lu", (unsigned long)view->rout_ohm);
    }
    lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + (2U * UI_VALUE_DY)),
              "RIN %5lu  ROUT %5s", (unsigned long)view->rin_ohm, rout);
    /* USER CODE END DiagnosticRoutDisplay */

    char gain[20];
    char shape[20];
    char hf[20];
    ui_format_cdb(gain, sizeof(gain), (int32_t)lroundf(view->gain_mid_db * 100.0f));
    ui_format_cdb(shape, sizeof(shape), (int32_t)lroundf(view->low_shape_db * 100.0f));
    ui_format_cdb(hf, sizeof(hf), (int32_t)lroundf(view->hf_droop_db * 100.0f));
    lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + (3U * UI_VALUE_DY)),
              "中频 %s dB", gain);
    lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + (4U * UI_VALUE_DY)),
              "低频 %s 高频 %s", shape, hf);

    lcd_set_font(&s_lcd, FONT_UI_TEXT,
                 view->ambiguous ? YELLOW : LGRAY, BLACK);
    if (view->c1_unobservable) {
        lcd_show_text(&s_lcd, UI_VALUE_X,
                      (uint16_t)(UI_VALUE_Y0 + (5U * UI_VALUE_DY)),
                      "C1 翻倍不可观测");
    } else if (view->ambiguous) {
        lcd_show_text(&s_lcd, UI_VALUE_X,
                      (uint16_t)(UI_VALUE_Y0 + (5U * UI_VALUE_DY)),
                      "结果存在歧义");
    } else {
        lcd_show_text(&s_lcd, UI_VALUE_X,
                      (uint16_t)(UI_VALUE_Y0 + (5U * UI_VALUE_DY)),
                      "R1-R4 C1-C3 已检查");
    }

    lcd_set_font(&s_lcd, FONT_UI_TEXT, LGRAY, BLACK);
    lcd_show_text(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + (6U * UI_VALUE_DY)),
                  "长按返回");
    lcd_set_font(&s_lcd, FONT_UI_MONO, LGRAY, BLACK);
    lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + (7U * UI_VALUE_DY)),
              "按 F 自动诊断");

    lcd_set_font(&s_lcd, FONT_UI_MONO, YELLOW, BLACK);
    ui_clear_status_line();
    lcd_print(&s_lcd, UI_VALUE_X, UI_STATUS_Y, "%-26.26s", "诊断完成");
    lcd_end_batch(&s_lcd);
    s_fault_active = true;
}

bool ui_fault_active(void)
{
    return s_fault_active;
}

void ui_show_sweep_progress(uint32_t done, uint32_t total, uint32_t freq_hz)
{
    if (!s_ready) {
        return;
    }

    ui_bode_leave();
    s_fault_active = false;

    const uint32_t percent = (total == 0U) ? 0U : ((done * 100U) / total);

    /* 只在进入扫频页时清一次；后续更新原地覆盖，避免中间三行闪黑。 */
    if (!s_sweep_progress_ready) {
        ui_clear_values();
        ui_draw_header();
        s_sweep_progress_ready = true;
    }

    const measurement_sweep_config_t config = measurement_sweep_run_config();
    const float decades =
        log10f((float)config.f_max_hz / (float)config.f_min_hz);
    uint32_t points_per_decade10 = 0U;
    if ((decades > 0.0f) && (total > 1U)) {
        points_per_decade10 =
            (uint32_t)lroundf(((float)(total - 1U) / decades) * 10.0f);
    }

    const measurement_point_t *points = measurement_points();
    const measurement_point_t *last =
        ((points != NULL) && (done > 0U)) ? &points[done - 1U] : NULL;
    char gain[16];
    char phase[16];
    if (last != NULL) {
        ui_bode_format_gain(last->gain_db, gain, sizeof(gain));
        ui_format_phase(last->phase_deg, phase, sizeof(phase));
    } else {
        (void)snprintf(gain, sizeof(gain), "----");
        (void)snprintf(phase, sizeof(phase), "----");
    }

    lcd_set_font(&s_lcd, FONT_UI_MONO, WHITE, BLACK);
    lcd_print(&s_lcd, UI_VALUE_X, UI_VALUE_Y0,
              "扫频   %3lu%%", (unsigned long)percent);
    lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + UI_VALUE_DY),
              "频率  %8lu Hz", (unsigned long)freq_hz);
    lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + (2U * UI_VALUE_DY)),
              "点数 %3lu/%3lu", (unsigned long)done, (unsigned long)total);
    lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + (3U * UI_VALUE_DY)),
              "增益   %5s dB", gain);
    lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + (4U * UI_VALUE_DY)),
              "相位   %6s deg", phase);
    lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + (5U * UI_VALUE_DY)),
              "下限   %lu Hz", (unsigned long)config.f_min_hz);
    lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + (6U * UI_VALUE_DY)),
              "上限   %lu Hz", (unsigned long)config.f_max_hz);
    lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + (7U * UI_VALUE_DY)),
              "对数 %lu.%lu 点/十倍频",
              (unsigned long)(points_per_decade10 / 10U),
              (unsigned long)(points_per_decade10 % 10U));

    lcd_set_font(&s_lcd, FONT_UI_MONO, YELLOW, BLACK);
    ui_clear_status_line();
    lcd_print(&s_lcd, UI_VALUE_X, UI_STATUS_Y, "%-26.26s", "扫频中...");
}

void ui_show_sweep_summary(float mid_gain_db, float cutoff_hz, uint32_t count)
{
    if (!s_ready) {
        return;
    }

    const measurement_sweep_config_t config = measurement_sweep_run_config();
    const float decades =
        log10f((float)config.f_max_hz / (float)config.f_min_hz);
    uint32_t points_per_decade10 = 0U;
    if ((decades > 0.0f) && (count > 1U)) {
        points_per_decade10 =
            (uint32_t)lroundf(((float)(count - 1U) / decades) * 10.0f);
    }

    ui_bode_leave();
    s_fault_active = false;
    ui_clear_values();
    ui_draw_header();
    s_sweep_progress_ready = false;
    lcd_set_font(&s_lcd, FONT_UI_MONO, WHITE, BLACK);
    lcd_print(&s_lcd, UI_VALUE_X, UI_VALUE_Y0, "扫频完成");
    lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + UI_VALUE_DY),
              "点数: %lu", (unsigned long)count);

    char gain[16];
    ui_bode_format_gain(mid_gain_db, gain, sizeof(gain));
    lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + (2U * UI_VALUE_DY)),
              "1 kHz: %s dB", gain);

    if (isfinite(cutoff_hz) && (cutoff_hz > 0.0f)) {
        lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + (3U * UI_VALUE_DY)),
                  "截止: %lu Hz", (unsigned long)lroundf(cutoff_hz));
    } else {
        lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + (3U * UI_VALUE_DY)),
                  "截止: ----");
    }
    lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + (4U * UI_VALUE_DY)),
              "下限: %lu Hz", (unsigned long)config.f_min_hz);
    lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + (5U * UI_VALUE_DY)),
              "上限: %lu Hz", (unsigned long)config.f_max_hz);
    lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + (6U * UI_VALUE_DY)),
              "对数 %lu.%lu 点/十倍频",
              (unsigned long)(points_per_decade10 / 10U),
              (unsigned long)(points_per_decade10 % 10U));
    lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + (7U * UI_VALUE_DY)),
              "短按采集 长按扫频");

    lcd_set_font(&s_lcd, FONT_UI_MONO, YELLOW, BLACK);
    ui_clear_status_line();
    lcd_print(&s_lcd, UI_VALUE_X, UI_STATUS_Y, "%-26.26s", "扫频完成");
}

void ui_show_error(const char *title, const char *reason, const char *hint1,
                   const char *hint2, const char *hint3, const char *hint4,
                   const char *hint5)
{
    if (!s_ready) {
        return;
    }

    ui_bode_leave();
    ui_clear_values();
    s_sweep_progress_ready = false;

    ui_clear_title_line();
    lcd_set_font(&s_lcd, FONT_UI_TEXT, RED, BLACK);
    lcd_show_text(&s_lcd, UI_VALUE_X, 8U, (title != NULL) ? title : "错误");

    lcd_set_font(&s_lcd, FONT_UI_TEXT, YELLOW, BLACK);
    lcd_show_text(&s_lcd, UI_VALUE_X, UI_VALUE_Y0,
                  (reason != NULL) ? reason : "未知错误");

    lcd_set_font(&s_lcd, FONT_UI_MONO, LGRAY, BLACK);
    lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + UI_VALUE_DY),
              "%s", (hint1 != NULL) ? hint1 : "");
    lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + (2U * UI_VALUE_DY)),
              "%s", (hint2 != NULL) ? hint2 : "");
    lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + (3U * UI_VALUE_DY)),
              "%s", (hint3 != NULL) ? hint3 : "");
    lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + (4U * UI_VALUE_DY)),
              "%s", (hint4 != NULL) ? hint4 : "");
    lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + (5U * UI_VALUE_DY)),
              "%s", (hint5 != NULL) ? hint5 : "");

    lcd_set_font(&s_lcd, FONT_UI_TEXT, LGRAY, BLACK);
    lcd_show_text(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + (6U * UI_VALUE_DY)),
                  "检查接线与供电");
    lcd_show_text(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + (7U * UI_VALUE_DY)),
                  "必要时重新上电");

    lcd_set_font(&s_lcd, FONT_UI_MONO, YELLOW, BLACK);
    ui_clear_status_line();
    lcd_print(&s_lcd, UI_VALUE_X, UI_STATUS_Y, "%-26.26s", "KEY1/C 重试");
}
