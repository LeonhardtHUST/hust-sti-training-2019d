/**
 * @file    ui.c
 * @brief   LCD 呈现：2.0 寸 ST7789（320x240、SPI2）上的分析结果与状态显示。
 *
 * 版式（横屏 320x240，16x8 ASCII 字模）：
 *     y=8    标题 "X PULSE"（3216 字模）
 *     y=48   副标题 "SIGNAL ANALYSER"
 *     y=72   CH1 VPP: xxxx mV
 *     y=96   CH2 VPP: xxxx mV
 *     y=120  CH1  DC: xxxx mV
 *     y=144  CH2  DC: xxxx mV
 *     y=168  PHASE  : xxx.x deg
 *     y=200  状态行（KEY1 提示 / ui_show_text）
 *
 * 单位换算只在本文件发生：sa_result 的电压单位是 V，屏幕按 mV 显示（整数）。
 * 每行都整行重画且格式定宽，旧值不会残留。
 */

#include <math.h>
#include <stdbool.h>
#include <stdint.h>

#include "ui.h"

#include "lcd_st7789.h"

/** @brief 行缓冲：整行填充时一次发 width 个像素，宽度上限 320。 */
static uint16_t s_line_buffer[320];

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

/** @brief 版式常量：数值行起点与行距。 */
#define UI_VALUE_X      16U
#define UI_VALUE_Y0     72U
#define UI_VALUE_DY     24U
#define UI_STATUS_Y     200U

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

void ui_init(void)
{
    lcd_init_dev(&s_lcd, LCD_2_00_INCH, LCD_ROTATE_90);

    lcd_set_font(&s_lcd, FONT_3216, GBLUE, BLACK);
    lcd_print(&s_lcd, UI_VALUE_X, 8U, "X PULSE");

    lcd_set_font(&s_lcd, FONT_1608, YELLOW, BLACK);
    lcd_print(&s_lcd, UI_VALUE_X, 48U, "SIGNAL ANALYSER");

    lcd_set_font(&s_lcd, FONT_1608, LGRAY, BLACK);
    lcd_print(&s_lcd, UI_VALUE_X, UI_STATUS_Y, "KEY1: SHORT/LONG");

    lcd_set_font(&s_lcd, FONT_1608, WHITE, BLACK);
    s_ready = true;
}

void ui_show_result(const sa_result_t *result)
{
    if (!s_ready || (result == NULL)) {
        return;
    }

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

    const uint32_t percent = (total == 0U) ? 0U : ((done * 100U) / total);
    lcd_set_font(&s_lcd, FONT_1608, WHITE, BLACK);
    lcd_print(&s_lcd, UI_VALUE_X, UI_VALUE_Y0,
              "SWEEP  %3lu%%", (unsigned long)percent);
    lcd_print(&s_lcd, UI_VALUE_X, (uint16_t)(UI_VALUE_Y0 + UI_VALUE_DY),
              "FREQ   %6lu Hz", (unsigned long)freq_hz);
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
