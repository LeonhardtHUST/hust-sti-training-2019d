/**
 * @file    lcd_st7789.h
 * @brief   ST7789 / ST7735S TFT 显示屏驱动接口（移植自 XPulse 例程 BSP/LCD_ST7789）。
 *
 * @note    文件名不能叫 lcd.h：framework-stm32cubeg4 自带
 *          Drivers/BSP/Components/Common/lcd.h，且它的 include 路径排在本工程前面，
 *          同名的 lcd.h 会被它抢先包含（同样用 LCD_H 守卫），本驱动的类型全部不可见。
 *
 *          支持例程里的四种屏型和新增的 1.8 寸 128x160；
 *          本工程用 LCD_1_80_INCH + LCD_ROTATE_90（横屏 160x128）。
 *          1.8 寸默认按 ST7735S 初始化；若模组实际是 ST7789，
 *          构建时加 -DLCD_1_80_CONTROLLER=7789。颜色反相加
 *          -DLCD_1_80_INVERT=1，红蓝互换加 -DLCD_1_80_BGR=1。
 *          字模支持 6x12（1206）、8x16（1608）、12x24（2412）与 16x32（3216）；
 *          当前 UI 统一使用 6x12，以便在 160x128 横屏上显示 26 字符 × 10 行。
 */

#ifndef LCD_ST7789_H
#define LCD_ST7789_H

#include <stdbool.h>
#include <stdint.h>

#include "lcd_font.h"
#include "lcd_port.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    LCD_0_96_INCH = 0,
    LCD_1_14_INCH,
    LCD_1_47_INCH,
    LCD_2_00_INCH,
    LCD_1_80_INCH,
} lcd_type;

/* 1.8 寸 128x160 常见控制器是 ST7735S；若买到 ST7789 版本，
 * 在 platformio.ini 的 build_flags 里加 -DLCD_1_80_CONTROLLER=7789。
 * LCD_1_80_INVERT=1 可把颜色反相，用于少数需要 INVON 的模组。 */
#ifndef LCD_1_80_CONTROLLER
#define LCD_1_80_CONTROLLER 7735
#endif
#ifndef LCD_1_80_INVERT
#define LCD_1_80_INVERT 0
#endif
/* 红蓝互换时置 1：MADCTL 的 BGR 位（0x08）。 */
#ifndef LCD_1_80_BGR
#define LCD_1_80_BGR 0
#endif
#define LCD_1_80_MADCTL(value) ((uint8_t)((value) | (LCD_1_80_BGR ? 0x08U : 0x00U)))

/* 1.8 寸 128x160 面板的可见区相对 132x162 GRAM 有偏移。
 * 本模组实测：源极列偏移 2、栅极行偏移 1；横屏时 x 用行偏移、
 * y 用列偏移。若换模组后左/右/下边缘出现彩线或切字，微调这两个值。 */
#ifndef LCD_1_80_COL_OFFSET
#define LCD_1_80_COL_OFFSET 2
#endif
#ifndef LCD_1_80_ROW_OFFSET
#define LCD_1_80_ROW_OFFSET 1
#endif

typedef enum {
    LCD_ROTATE_0 = 0,
    LCD_ROTATE_180,
    LCD_ROTATE_90,
    LCD_ROTATE_270
} lcd_rotate;

typedef struct {
    const char *name;
    lcd_type    type;
    lcd_rotate  rotate;
    uint16_t    width;
    uint16_t    height;
} lcd_hw;

typedef struct {
    lcd_io          *io;
    lcd_hw          *hw;
    lcd_font         font;
    uint16_t        *line_buffer;
    uint16_t        *frame_buffer;
    uint32_t         timeout;
    bool             batch;       /*!< 批量绘制：暂不 flush */
    bool             dirty;       /*!< 有未提交的像素 */
    uint16_t         dirty_x0;
    uint16_t         dirty_y0;
    uint16_t         dirty_x1;
    uint16_t         dirty_y1;
} lcd;

extern lcd_hw lcd_hw_0_96;
extern lcd_hw lcd_hw_1_14;
extern lcd_hw lcd_hw_1_47;
extern lcd_hw lcd_hw_2_00;
extern lcd_hw lcd_hw_1_80;

void lcd_init_dev(lcd *plcd, lcd_type type, lcd_rotate rotate);
void lcd_init_hw(lcd *plcd);
void lcd_clear(lcd *plcd, uint16_t color);

void lcd_draw_point(lcd *plcd, uint16_t x, uint16_t y, uint16_t color);
void lcd_show_char(lcd *plcd, uint16_t x, uint16_t y, uint16_t chr);
void lcd_show_string(lcd *plcd, uint16_t x, uint16_t y, const char *p);
void lcd_print(lcd *plcd, uint16_t x, uint16_t y, const char *fmt, ...);
void lcd_draw_line(lcd *plcd, uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t color);
/** @brief 抗锯齿直线；只用于拟合曲线，原始折线用 lcd_draw_line。 */
void lcd_draw_line_aa(lcd *plcd, uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t color);
void lcd_draw_rectangle(lcd *plcd, uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t color);
void lcd_fill(lcd *plcd, uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t color);
void lcd_set_font(lcd *plcd, font_type type, uint16_t front_color, uint16_t back_color);
void lcd_show_picture(lcd *plcd, uint16_t x, uint16_t y, uint16_t width, uint16_t height, const uint8_t *pic);
void lcd_set_address(lcd *plcd, uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2);

/** @brief 绑定 RGB565 帧缓冲；NULL 恢复直写模式。 */
void lcd_set_frame_buffer(lcd *plcd, uint16_t *buffer);

/** @brief 批量绘制开始 / 结束；结束时只 flush 脏矩形。 */
void lcd_begin_batch(lcd *plcd);
void lcd_end_batch(lcd *plcd);

/** @brief 立即提交脏矩形（帧缓冲模式）。 */
void lcd_present(lcd *plcd);

/** @brief 用 HarmonyOS 比例字体显示一行 UTF-8 文本。 */
void lcd_show_text(lcd *plcd, uint16_t x, uint16_t y, const char *text);

void lcd_write_reg_data(lcd_io *lcdio, int len, ...);
#define NUMARGS(...) (sizeof((int[]){__VA_ARGS__}) / sizeof(int))
#define lcd_config_reg(x, ...) lcd_write_reg_data(x, NUMARGS(__VA_ARGS__), __VA_ARGS__)

/* 画笔颜色（RGB565） */
#define WHITE       0xFFFF
#define BLACK       0x0000
#define BLUE        0x001F
#define BRED        0xF81F
#define GRED        0xFFE0
#define GBLUE       0x07FF
#define RED         0xF800
#define MAGENTA     0xF81F
#define GREEN       0x07E0
#define CYAN        0x7FFF
#define YELLOW      0xFFE0
#define BROWN       0xBC40
#define BRRED       0xFC07
#define GRAY        0x8430
#define DARKBLUE    0x01CF
#define LIGHTBLUE   0x7D7C
#define GRAYBLUE    0x5458
#define LIGHTGREEN  0x841F
#define LGRAY       0xC618
#define LGRAYBLUE   0xA651
#define LBBLUE      0x2B12

#ifdef __cplusplus
}
#endif

#endif /* LCD_ST7789_H */
