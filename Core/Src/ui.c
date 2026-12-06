/**
 * @file    ui.c
 * @brief   LCD 呈现：1.8 寸 128x160 TFT（横屏 160x128、SPI2）上的结果与状态。
 *
 * 版式（横屏 160x128，8x16 ASCII 字模，20 字符 x 8 行）：
 *     y=8    副标题 "SIGNAL ANALYSER"
 *     y=24   CH1 VPP: xxxx mV
 *     y=40   CH2 VPP: xxxx mV
 *     y=56   CH1  DC: xxxx mV
 *     y=72   CH2  DC: xxxx mV
 *     y=88   PHASE  : xxx.x deg
 *     y=104  状态行（KEY1 提示 / ui_show_text）
 *
 * 1.8 寸模组顶部约 8 px 被边框/可见区吃掉，所以整组内容从 y=8 起画；
 * 删掉标题后剩下的行整体上移一行，底部留 16 px 空白。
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

/** @brief Bode 页状态：有效点、光标与拟合结果。 */
static bool     s_bode_active;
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

/** @brief 版式常量：数值行起点与行距。 */
#define UI_VALUE_X      0U
#define UI_VALUE_Y0     24U
#define UI_VALUE_DY     16U
#define UI_STATUS_Y     104U
#define UI_VALUE_LAST_Y (UI_STATUS_Y - 1U)

/** @brief Bode 页版式：左侧留 4 字符给 dB 标尺，右侧留 2 px 边距。 */
#define UI_BODE_TITLE_Y   8U
#define UI_BODE_X0        28U
#define UI_BODE_X1        157U
#define UI_BODE_Y0        24U
#define UI_BODE_Y1        87U
#define UI_BODE_READ_X    28U
#define UI_BODE_READ_Y    88U
#define UI_BODE_SUMMARY_Y 104U

/** @brief 清空 y=24..103 的数值区，避免短行覆盖长行后留下残字。 */
static void ui_clear_values(void)
{
    lcd_fill(&s_lcd, 0U, UI_VALUE_Y0, (uint16_t)(s_lcd.hw->width - 1U), UI_VALUE_LAST_Y,
             BLACK);
}

/**
 * @brief 显示一项电压（输入 V，屏幕 mV，整数）。
 * @param y     行坐标
 * @param label 定宽标签（形如 "CH1 VPP:"）
 * @param volts 电压；负值视为非法结果
 */
static void ui_show_mv(uint16_t y, const char *label, float volts)
{
    if (!(volts >= 0.0f)) {
        /* SA_INVALID_RESULT 是负值；NaN 也走这里。合法的 Vpp / 直流偏置都不会为负。 */
        lcd_print(&s_lcd, UI_VALUE_X, y, "%s %4s mV", label, "----");
        return;
    }

    int mv = (int)((volts * 1000.0f) + 0.5f);
    lcd_print(&s_lcd, UI_VALUE_X, y, "%s %4d mV", label, mv);
}

/**
 * @brief 显示相位差（输入 deg，屏幕保留 1 位小数）。
 * @param y   行坐标
 * @param deg 相位差大小；负值视为非法结果
 */
static void ui_show_phase(uint16_t y, float deg)
{
    if (!(deg >= 0.0f)) {
        lcd_print(&s_lcd, UI_VALUE_X, y, "%s %3s.%s deg", "PHASE  :", "--", "-");
        return;
    }

    int deg10 = (int)((deg * 10.0f) + 0.5f);
    if (deg10 > 1800) {
        deg10 = 1800;
    }
    lcd_print(&s_lcd, UI_VALUE_X, y, "%s %3d.%d deg", "PHASE  :", deg10 / 10, deg10 % 10);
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
    /* 屏幕只有 5 字符宽度；本工程扫频上限 100 kHz，这里只做防御性夹紧。 */
    if (hz > 999999U) {
        hz = 999999U;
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

/** @brief 用固定颜色画一条由所有有效点组成的折线。 */
static void ui_bode_draw_polyline(const float *values, uint16_t color)
{
    bool started = false;
    uint16_t previous_x = 0U;
    uint16_t previous_y = 0U;

    for (uint32_t index = 0U; index < s_bode_count; index++) {
        if (!isfinite(values[index])) {
            started = false;
            continue;
        }

        const uint16_t x = ui_bode_x_for_freq(s_bode_freq_hz[index]);
        const uint16_t y = ui_bode_y_for_gain(values[index]);
        if (started) {
            lcd_draw_line(&s_lcd, previous_x, previous_y, x, y, color);
        }
        previous_x = x;
        previous_y = y;
        started = true;
    }
}

/** @brief 重画绘图区：网格、坐标轴、−3 dB 线、截止频率、拟合线和原始线。 */
static void ui_bode_draw_plot(void)
{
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

    /* 先画淡色拟合线，再画原始折线，保证原始数据在最上层。 */
    ui_bode_draw_polyline(s_bode_fit_db, LIGHTBLUE);
    ui_bode_draw_polyline(s_bode_gain_db, GREEN);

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
}

/** @brief 光标读数行：F=1.00k G=-3.4（始终 15 字符，覆盖旧内容）。 */
static void ui_bode_draw_readout(void)
{
    char frequency[16];
    char gain[16];
    ui_bode_format_freq(s_bode_freq_hz[s_bode_cursor], frequency, sizeof(frequency));
    ui_bode_format_gain(s_bode_gain_db[s_bode_cursor], gain, sizeof(gain));

    lcd_set_font(&s_lcd, FONT_1608, WHITE, BLACK);
    lcd_print(&s_lcd, UI_BODE_READ_X, UI_BODE_READ_Y, "F=%-5s G=%-5s",
              frequency, gain);
}

/** @brief 底部摘要：MID+12.3 FC1.00k。 */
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

    char summary[24];
    (void)snprintf(summary, sizeof(summary), "MID%-5s FC%-5s", gain, frequency);

    lcd_set_font(&s_lcd, FONT_1608, YELLOW, BLACK);
    lcd_print(&s_lcd, UI_VALUE_X, UI_BODE_SUMMARY_Y, "%-20.20s", summary);
}

/** @brief 首次进入 Bode 页：标题、上下 dB 标尺、绘图区、读数、摘要。 */
static void ui_bode_render_all(void)
{
    lcd_set_font(&s_lcd, FONT_1608, YELLOW, BLACK);
    lcd_print(&s_lcd, UI_VALUE_X, UI_BODE_TITLE_Y, "%-20.20s",
              "BODE K1=NXT HOLD=NEW");

    lcd_set_font(&s_lcd, FONT_1608, LGRAY, BLACK);
    lcd_print(&s_lcd, 0U, UI_BODE_Y0, "%+3d", (int)lroundf(s_bode_top_db));
    lcd_print(&s_lcd, 0U, 80U, "%+3d", (int)lroundf(s_bode_bottom_db));

    ui_bode_draw_plot();
    ui_bode_draw_readout();
    ui_bode_draw_summary();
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

void ui_bode_leave(void)
{
    s_bode_active = false;
}

void ui_init(void)
{
    lcd_init_dev(&s_lcd, LCD_1_80_INCH, LCD_ROTATE_90);

    /* 顶部约 8 px 被边框遮住：从 y=8 起画，第一行不切字。 */
    lcd_set_font(&s_lcd, FONT_1608, YELLOW, BLACK);
    lcd_print(&s_lcd, UI_VALUE_X, 8U, "SIGNAL ANALYSER");

    lcd_set_font(&s_lcd, FONT_1608, LGRAY, BLACK);
    lcd_print(&s_lcd, UI_VALUE_X, UI_STATUS_Y, "KEY1: SHORT/LONG");

    lcd_set_font(&s_lcd, FONT_1608, WHITE, BLACK);
    s_sweep_progress_ready = false;
    s_ready = true;
}

void ui_show_result(const sa_result_t *result)
{
    if (!s_ready || (result == NULL)) {
        return;
    }

    ui_bode_leave();
    ui_clear_values();
    s_sweep_progress_ready = false;
    lcd_set_font(&s_lcd, FONT_1608, WHITE, BLACK);

    ui_show_mv(UI_VALUE_Y0, "CH1 VPP:", result->channel[0].vpp);
    ui_show_mv((uint16_t)(UI_VALUE_Y0 + UI_VALUE_DY), "CH2 VPP:", result->channel[1].vpp);
    ui_show_mv((uint16_t)(UI_VALUE_Y0 + (2U * UI_VALUE_DY)), "CH1  DC:", result->channel[0].dc_offset);
    ui_show_mv((uint16_t)(UI_VALUE_Y0 + (3U * UI_VALUE_DY)), "CH2  DC:", result->channel[1].dc_offset);
    ui_show_phase((uint16_t)(UI_VALUE_Y0 + (4U * UI_VALUE_DY)), result->phase_deg);
}

void ui_show_text(const char *text)
{
    if (!s_ready || (text == NULL)) {
        return;
    }

    lcd_set_font(&s_lcd, FONT_1608, YELLOW, BLACK);
    /* %-20s 定宽，短文本会补空格盖掉上一行残留。 */
    lcd_print(&s_lcd, UI_VALUE_X, UI_STATUS_Y, "%-20s", text);
}

void ui_show_sweep_progress(uint32_t done, uint32_t total, uint32_t freq_hz)
{
    if (!s_ready) {
        return;
    }

    ui_bode_leave();

    const uint32_t percent = (total == 0U) ? 0U : ((done * 100U) / total);

    /* 只在进入扫频页时清一次；后续更新原地覆盖，避免中间三行闪黑。 */
    if (!s_sweep_progress_ready) {
        ui_clear_values();
        s_sweep_progress_ready = true;
    }

    lcd_set_font(&s_lcd, FONT_1608, WHITE, BLACK);
    lcd_print(&s_lcd, UI_VALUE_X, UI_VALUE_Y0,
              "SWEEP   %3lu%%", (unsigned long)percent);
    lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + UI_VALUE_DY),
              "FREQ  %8lu Hz", (unsigned long)freq_hz);
    lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + (2U * UI_VALUE_DY)),
              "POINTS %3lu/%3lu", (unsigned long)done, (unsigned long)total);

    lcd_set_font(&s_lcd, FONT_1608, YELLOW, BLACK);
    lcd_print(&s_lcd, UI_VALUE_X, UI_STATUS_Y, "%-20s", "SWEEPING...");
}

void ui_show_sweep_summary(float mid_gain_db, float cutoff_hz, uint32_t count)
{
    if (!s_ready) {
        return;
    }

    ui_bode_leave();
    ui_clear_values();
    s_sweep_progress_ready = false;
    lcd_set_font(&s_lcd, FONT_1608, WHITE, BLACK);
    lcd_print(&s_lcd, UI_VALUE_X, UI_VALUE_Y0, "SWEEP DONE");
    lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + UI_VALUE_DY),
              "POINTS: %lu", (unsigned long)count);

    if (isfinite(mid_gain_db)) {
        const bool negative = mid_gain_db < 0.0f;
        const uint32_t gain10 = (uint32_t)lroundf(fabsf(mid_gain_db) * 10.0f);
        lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + (2U * UI_VALUE_DY)),
                  "MID GAIN: %s%lu.%lu dB",
                  negative ? "-" : "",
                  (unsigned long)(gain10 / 10U),
                  (unsigned long)(gain10 % 10U));
    } else {
        lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + (2U * UI_VALUE_DY)),
                  "MID GAIN: ----");
    }

    if (isfinite(cutoff_hz) && (cutoff_hz > 0.0f)) {
        lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + (3U * UI_VALUE_DY)),
                  "FC: %lu Hz", (unsigned long)lroundf(cutoff_hz));
    } else {
        lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + (3U * UI_VALUE_DY)),
                  "FC: ----");
    }

    lcd_set_font(&s_lcd, FONT_1608, YELLOW, BLACK);
    lcd_print(&s_lcd, UI_VALUE_X, UI_STATUS_Y, "%-20s", "SWEEP DONE");
}

void ui_show_error(const char *title, const char *reason, const char *hint1,
                   const char *hint2, const char *hint3)
{
    if (!s_ready) {
        return;
    }

    ui_bode_leave();
    ui_clear_values();
    s_sweep_progress_ready = false;

    lcd_set_font(&s_lcd, FONT_1608, RED, BLACK);
    lcd_print(&s_lcd, UI_VALUE_X, UI_VALUE_Y0, "%-20.20s",
              (title != NULL) ? title : "ERROR");

    lcd_set_font(&s_lcd, FONT_1608, YELLOW, BLACK);
    lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + UI_VALUE_DY),
              "%-20.20s", (reason != NULL) ? reason : "UNKNOWN");

    lcd_set_font(&s_lcd, FONT_1608, LGRAY, BLACK);
    lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + (2U * UI_VALUE_DY)),
              "%-20.20s", (hint1 != NULL) ? hint1 : "");
    lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + (3U * UI_VALUE_DY)),
              "%-20.20s", (hint2 != NULL) ? hint2 : "");
    lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + (4U * UI_VALUE_DY)),
              "%-20.20s", (hint3 != NULL) ? hint3 : "");

    lcd_set_font(&s_lcd, FONT_1608, YELLOW, BLACK);
    lcd_print(&s_lcd, UI_VALUE_X, UI_STATUS_Y, "%-20.20s", "KEY1/C TO RETRY");
}
