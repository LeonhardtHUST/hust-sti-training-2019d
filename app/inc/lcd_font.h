/**
 * @file    lcd_font.h
 * @brief   TFT 屏 ASCII 字模表接口（移植自 XPulse 例程 BSP/LCD_ST7789）。
 *
 * @note    字模表完整保留：1206 / 1608 / 2412 / 3216 四套，每套 96 个可见字符，
 *          不裁剪，避免显示时缺字。
 */

#ifndef LCD_FONT_H
#define LCD_FONT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    FONT_1206 = 0,
    FONT_1608,
    FONT_2412,
    FONT_3216,
    FONT_UI_MONO,   /*!< JetBrains Maple Mono 10 px，6 px 步进，混排中文 */
    FONT_UI_TEXT,   /*!< HarmonyOS Sans SC 11 px，比例 Latin + 中文 */
    FONT_MAX        = FONT_UI_TEXT,
    FONT_DEFAULT    = FONT_UI_MONO,
} font_type;

typedef struct {
    uint16_t width;
    uint16_t height;
    uint16_t bytes;
    uint16_t front_color;
    uint16_t back_color;
    font_type type;
    const uint8_t *addr;
} lcd_font;

extern const lcd_font lcd_fonts[];

extern const unsigned char ascii_1206[][12];
extern const unsigned char ascii_1608[][16];
extern const unsigned char ascii_2412[][48];
extern const unsigned char ascii_3216[][64];

#ifdef __cplusplus
}
#endif

#endif /* LCD_FONT_H */
