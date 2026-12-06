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
#include <stdint.h>

#include "ui.h"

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

/** @brief 版式常量：数值行起点与行距。 */
#define UI_VALUE_X      0U
#define UI_VALUE_Y0     24U
#define UI_VALUE_DY     16U
#define UI_STATUS_Y     104U
#define UI_VALUE_LAST_Y (UI_STATUS_Y - 1U)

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
