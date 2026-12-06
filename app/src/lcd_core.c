/**
 * @file    lcd_core.c
 * @brief   ST7789 / ST7735S 初始化、清屏、画点/线/矩形/填充与 ASCII 字符显示。
 *
 * @note    移植自 XPulse 例程 BSP/LCD_ST7789/lcd_core.c：
 *          - 保留四种例程屏型，新增 1.8 寸 128x160（默认 ST7735S）；
 *            本工程用 1.8 寸 + 90°（160x128 横屏）；
 *          - line_buffer 非空时整行批量填充，避免逐点设置地址窗口；
 *          - 字符显示支持 8 / 16 像素宽的 1608 与 3216 字模（见 lcd_st7789.h 的说明）；
 *          - 例程里未接入的 logo / picture 只保留画图函数，不依赖 picture.h。
 */

#include <stdarg.h>
#include <stdio.h>

#include "lcd_st7789.h"

lcd_hw lcd_hw_0_96 = {
    .name   = "0.96 inch",
    .type   = LCD_0_96_INCH,
    .rotate = LCD_ROTATE_270,
    .width  = 160,
    .height = 80,
};

lcd_hw lcd_hw_1_14 = {
    .name   = "1.14 inch",
    .type   = LCD_1_14_INCH,
    .rotate = LCD_ROTATE_270,
    .width  = 240,
    .height = 135,
};

lcd_hw lcd_hw_1_47 = {
    .name   = "1.47 inch",
    .type   = LCD_1_47_INCH,
    .rotate = LCD_ROTATE_270,
    .width  = 320,
    .height = 172,
};

lcd_hw lcd_hw_2_00 = {
    .name   = "2.00 inch",
    .type   = LCD_2_00_INCH,
    .rotate = LCD_ROTATE_270,
    .width  = 320,
    .height = 240,
};

/* 描述符里的 width/height 是 ROTATE_90/270 下的逻辑宽高。
 * 1.8 寸面板原生 128x160，横屏后是 160x128。 */
lcd_hw lcd_hw_1_80 = {
    .name   = "1.80 inch",
    .type   = LCD_1_80_INCH,
    .rotate = LCD_ROTATE_90,
    .width  = 160,
    .height = 128,
};

static lcd_hw *const lcd_hw_desc[] = {
    &lcd_hw_0_96,
    &lcd_hw_1_14,
    &lcd_hw_1_47,
    &lcd_hw_2_00,
    &lcd_hw_1_80,
};

static const uint8_t lcd_cfg_order[][4] = {
    /* 0.96 inch */
    {0x08, 0xC8, 0x78, 0xA8},
    /* 1.14 inch */
    {0x00, 0xC0, 0x70, 0xA0},
    /* 1.47 inch */
    {0x00, 0xC0, 0x70, 0xA0},
    /* 2.00 inch */
    {0x00, 0xC0, 0x70, 0xA0},
    /* 1.80 inch：ST7735S / ST7789 都接受 0x00 / 0xC0 / 0x60 / 0xA0
     * 的 MV/MX/MY 组合；BGR 位由 LCD_1_80_BGR 决定。 */
    {LCD_1_80_MADCTL(0x00), LCD_1_80_MADCTL(0xC0), LCD_1_80_MADCTL(0x60),
     LCD_1_80_MADCTL(0xA0)},
};

static const uint8_t lcd_cfg_address[][4][4] = {
    /* 0.96 inch */
    {{26, 26, 1, 1}, {26, 26, 1, 1}, {1, 1, 26, 26}, {1, 1, 26, 26}},
    /* 1.14 inch */
    {{52, 52, 40, 40}, {53, 53, 40, 40}, {40, 40, 53, 53}, {40, 40, 52, 52}},
    /* 1.47 inch */
    {{34, 34, 0, 0}, {34, 34, 0, 0}, {0, 0, 34, 34}, {0, 0, 34, 34}},
    /* 2.00 inch */
    {{0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}},
    /* 1.80 inch：128x160 面板的可见区在 132x162 GRAM 内偏移。
     * 竖屏为 (列 2, 行 1)；横屏 90/270 交换成 (行 1, 列 2)。 */
    {{LCD_1_80_COL_OFFSET, LCD_1_80_COL_OFFSET, LCD_1_80_ROW_OFFSET, LCD_1_80_ROW_OFFSET},
     {LCD_1_80_COL_OFFSET, LCD_1_80_COL_OFFSET, LCD_1_80_ROW_OFFSET, LCD_1_80_ROW_OFFSET},
     {LCD_1_80_ROW_OFFSET, LCD_1_80_ROW_OFFSET, LCD_1_80_COL_OFFSET, LCD_1_80_COL_OFFSET},
     {LCD_1_80_ROW_OFFSET, LCD_1_80_ROW_OFFSET, LCD_1_80_COL_OFFSET, LCD_1_80_COL_OFFSET}},
};

/**
 * @brief 设置起始 / 结束地址窗口。
 * @param x1,x2 列起始 / 结束地址
 * @param y1,y2 行起始 / 结束地址
 */
void lcd_set_address(lcd *plcd, uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2)
{
    const uint8_t *offset = lcd_cfg_address[plcd->hw->type][plcd->hw->rotate];

    /* 列地址设置 */
    lcd_config_reg(plcd->io, 0x2A);
    lcd_write_halfword(plcd->io, (uint16_t)(x1 + offset[0]));
    lcd_write_halfword(plcd->io, (uint16_t)(x2 + offset[1]));
    /* 行地址设置 */
    lcd_config_reg(plcd->io, 0x2B);
    lcd_write_halfword(plcd->io, (uint16_t)(y1 + offset[2]));
    lcd_write_halfword(plcd->io, (uint16_t)(y2 + offset[3]));
    /* 储存器写 */
    lcd_config_reg(plcd->io, 0x2C);
}

static void lcd_config_reg_1_14(lcd *plcd)
{
    /* sleep out */
    lcd_config_reg(plcd->io, 0x11);
    lcd_delay(5);

    /* 设置显示方向 */
    lcd_config_reg(plcd->io, 0x36, lcd_cfg_order[plcd->hw->type][plcd->hw->rotate]);

    /* 16bit/pixel */
    lcd_config_reg(plcd->io, 0x3A, 0x05);

    /* Porch Setting */
    lcd_config_reg(plcd->io, 0xB2, 0x0C, 0x0C, 0x00, 0x33, 0x33);

    /* Gate Control */
    lcd_config_reg(plcd->io, 0xB7, 0x35);

    /* VCOM Setting */
    lcd_config_reg(plcd->io, 0xBB, 0x19);

    lcd_config_reg(plcd->io, 0xC0, 0x2C);

    /* VDV and VRH Command Enable */
    lcd_config_reg(plcd->io, 0xC2, 0x01);

    /* VRH Set */
    lcd_config_reg(plcd->io, 0xC3, 0x12);

    /* VDV Set */
    lcd_config_reg(plcd->io, 0xC4, 0x20);

    /* Frame Rate Control in Normal Mode */
    lcd_config_reg(plcd->io, 0xC6, 0x0F);

    /* Power Control 1 */
    lcd_config_reg(plcd->io, 0xD0, 0xA4, 0xA1);

    /* Positive Voltage Gamma Control */
    lcd_config_reg(plcd->io, 0xE0, 0xD0, 0x04, 0x0D, 0x11, 0x13, 0x2B, 0x3F, 0x54, 0x4C, 0x18, 0x0D,
                   0x0B, 0x1F, 0x23);

    /* Negative Voltage Gamma Control */
    lcd_config_reg(plcd->io, 0xE1, 0xD0, 0x04, 0x0C, 0x11, 0x13, 0x2C, 0x3F, 0x44, 0x51, 0x2F, 0x1F,
                   0x1F, 0x20, 0x23);

    /* Display inversion */
    lcd_config_reg(plcd->io, 0x21);

    /* Display on */
    lcd_config_reg(plcd->io, 0x29);
}

static void lcd_config_reg_1_47(lcd *plcd)
{
    /* sleep out */
    lcd_config_reg(plcd->io, 0x11);
    lcd_delay(5);

    /* 设置显示方向 */
    lcd_config_reg(plcd->io, 0x36, lcd_cfg_order[plcd->hw->type][plcd->hw->rotate]);

    /* 16bit/pixel */
    lcd_config_reg(plcd->io, 0x3A, 0x05);

    /* Porch Setting */
    lcd_config_reg(plcd->io, 0xB2, 0x0C, 0x0C, 0x00, 0x33, 0x33);

    /* Gate Control */
    lcd_config_reg(plcd->io, 0xB7, 0x35);

    /* VCOM Setting */
    lcd_config_reg(plcd->io, 0xBB, 0x35);

    lcd_config_reg(plcd->io, 0xC0, 0x2C);

    /* VDV and VRH Command Enable */
    lcd_config_reg(plcd->io, 0xC2, 0x01);

    /* VRH Set */
    lcd_config_reg(plcd->io, 0xC3, 0x13);

    /* VDV Set */
    lcd_config_reg(plcd->io, 0xC4, 0x20);

    /* Frame Rate Control in Normal Mode */
    lcd_config_reg(plcd->io, 0xC6, 0x0F);

    /* Power Control 1 */
    lcd_config_reg(plcd->io, 0xD0, 0xA4, 0xA1);

    lcd_config_reg(plcd->io, 0xD6, 0xA1);

    /* Positive Voltage Gamma Control */
    lcd_config_reg(plcd->io, 0xE0, 0xF0, 0x00, 0x04, 0x04, 0x04, 0x05, 0x29, 0x33, 0x3E, 0x38, 0x12,
                   0x12, 0x28, 0x30);

    /* Negative Voltage Gamma Control */
    lcd_config_reg(plcd->io, 0xE1, 0xF0, 0x07, 0x0A, 0x0D, 0x0B, 0x07, 0x28, 0x33, 0x3E, 0x36, 0x14,
                   0x14, 0x29, 0x32);

    /* Display inversion */
    lcd_config_reg(plcd->io, 0x21);

    lcd_config_reg(plcd->io, 0x11);

    lcd_delay(120);

    /* Display on */
    lcd_config_reg(plcd->io, 0x29);
}

static void lcd_config_reg_2_00(lcd *plcd)
{
    /* sleep out */
    lcd_config_reg(plcd->io, 0x11);
    lcd_delay(5);

    /* 设置显示方向 */
    lcd_config_reg(plcd->io, 0x36, lcd_cfg_order[plcd->hw->type][plcd->hw->rotate]);

    /* 16bit/pixel */
    lcd_config_reg(plcd->io, 0x3A, 0x05);

    /* Porch Setting */
    lcd_config_reg(plcd->io, 0xB2, 0x0C, 0x0C, 0x00, 0x33, 0x33);

    /* Gate Control */
    lcd_config_reg(plcd->io, 0xB7, 0x35);

    /* VCOM Setting */
    lcd_config_reg(plcd->io, 0xBB, 0x32);

    /* VDV and VRH Command Enable */
    lcd_config_reg(plcd->io, 0xC2, 0x01);

    /* VRH Set */
    lcd_config_reg(plcd->io, 0xC3, 0x15);

    /* VDV Set */
    lcd_config_reg(plcd->io, 0xC4, 0x20);

    /* Frame Rate Control in Normal Mode */
    lcd_config_reg(plcd->io, 0xC6, 0x0F);

    /* Power Control 1 */
    lcd_config_reg(plcd->io, 0xD0, 0xA4, 0xA1);

    /* Positive Voltage Gamma Control */
    lcd_config_reg(plcd->io, 0xE0, 0xD0, 0x08, 0x0E, 0x09, 0x09, 0x05, 0x31, 0x33, 0x48, 0x17, 0x14,
                   0x15, 0x31, 0x34);

    /* Negative Voltage Gamma Control */
    lcd_config_reg(plcd->io, 0xE1, 0xD0, 0x08, 0x0E, 0x09, 0x09, 0x15, 0x31, 0x33, 0x48, 0x17, 0x14,
                   0x15, 0x31, 0x34);

    /* Display inversion */
    lcd_config_reg(plcd->io, 0x21);

    /* Display on */
    lcd_config_reg(plcd->io, 0x29);
}

#if LCD_1_80_CONTROLLER == 7789
/* ST7789 128x160 精简初始化：只写必要寄存器，电泳/伽马用上电默认值。 */
static void lcd_config_reg_1_80(lcd *plcd)
{
    lcd_config_reg(plcd->io, 0x01); /* soft reset */
    lcd_delay(150);

    lcd_config_reg(plcd->io, 0x11); /* sleep out */
    lcd_delay(120);

    lcd_config_reg(plcd->io, 0x36, lcd_cfg_order[plcd->hw->type][plcd->hw->rotate]);

    /* 16bit/pixel */
    lcd_config_reg(plcd->io, 0x3A, 0x05);

#if LCD_1_80_INVERT
    lcd_config_reg(plcd->io, 0x21); /* display inversion on */
#else
    lcd_config_reg(plcd->io, 0x20); /* display inversion off */
#endif

    lcd_config_reg(plcd->io, 0x13); /* normal display mode */
    lcd_config_reg(plcd->io, 0x29); /* display on */
    lcd_delay(100);
}
#else
/* ST7735S 128x160（常见 1.8 寸 SPI 模组）初始化。 */
static void lcd_config_reg_1_80(lcd *plcd)
{
    lcd_config_reg(plcd->io, 0x01); /* soft reset */
    lcd_delay(150);

    lcd_config_reg(plcd->io, 0x11); /* sleep out */
    lcd_delay(120);

    /* Frame rate control */
    lcd_config_reg(plcd->io, 0xB1, 0x01, 0x2C, 0x2D);
    lcd_config_reg(plcd->io, 0xB2, 0x01, 0x2C, 0x2D);
    lcd_config_reg(plcd->io, 0xB3, 0x01, 0x2C, 0x2D, 0x01, 0x2C, 0x2D);

    /* Display inversion control */
    lcd_config_reg(plcd->io, 0xB4, 0x07);

    /* Power control */
    lcd_config_reg(plcd->io, 0xC0, 0xA2, 0x02, 0x84);
    lcd_config_reg(plcd->io, 0xC1, 0xC5);
    lcd_config_reg(plcd->io, 0xC2, 0x0A, 0x00);
    lcd_config_reg(plcd->io, 0xC3, 0x8A, 0x2A);
    lcd_config_reg(plcd->io, 0xC4, 0x8A, 0xEE);
    lcd_config_reg(plcd->io, 0xC5, 0x0E);

#if LCD_1_80_INVERT
    lcd_config_reg(plcd->io, 0x21); /* display inversion on */
#else
    lcd_config_reg(plcd->io, 0x20); /* display inversion off */
#endif

    lcd_config_reg(plcd->io, 0x36, lcd_cfg_order[plcd->hw->type][plcd->hw->rotate]);

    /* 16bit/pixel */
    lcd_config_reg(plcd->io, 0x3A, 0x05);

    /* 1.8 寸 128x160 的可见窗口；驱动每次绘图还会重设地址窗口。 */
    lcd_config_reg(plcd->io, 0x2A, 0x00, 0x00, 0x00, 0x7F);
    lcd_config_reg(plcd->io, 0x2B, 0x00, 0x00, 0x00, 0x9F);

    /* Gamma */
    lcd_config_reg(plcd->io, 0xE0, 0x02, 0x1C, 0x07, 0x12, 0x37, 0x32, 0x29, 0x2D,
                   0x29, 0x25, 0x2B, 0x39, 0x00, 0x01, 0x03, 0x10);
    lcd_config_reg(plcd->io, 0xE1, 0x03, 0x1D, 0x07, 0x06, 0x2E, 0x2C, 0x29, 0x2D,
                   0x2E, 0x2E, 0x37, 0x3F, 0x00, 0x00, 0x02, 0x10);

    lcd_config_reg(plcd->io, 0x13); /* normal display mode */

    /* 1.8 寸面板 160 行：显式把滚动区设回整屏、起始行清零，
     * 避免上电残留的 VSCSAD 让画面循环移位。 */
    lcd_config_reg(plcd->io, 0x33, 0x00, 0xA0, 0x00); /* VSCRDEF: 0 + 160 + 0 */
    lcd_config_reg(plcd->io, 0x37, 0x00);             /* VSCSAD = 0 */

    lcd_config_reg(plcd->io, 0x29); /* display on */
    lcd_delay(100);
}
#endif

void lcd_init_hw(lcd *plcd)
{
    lcd_io_rst(plcd->io, false);
    lcd_delay(100);
    lcd_io_rst(plcd->io, true);
    lcd_delay(100);

    /* 打开背光 */
    lcd_io_bl(plcd->io, true);
    lcd_delay(100);

    switch (plcd->hw->type) {
        case LCD_0_96_INCH:
            break;
        case LCD_1_14_INCH:
            lcd_config_reg_1_14(plcd);
            break;
        case LCD_1_47_INCH:
            lcd_config_reg_1_47(plcd);
            break;
        case LCD_2_00_INCH:
            lcd_config_reg_2_00(plcd);
            break;
        case LCD_1_80_INCH:
            lcd_config_reg_1_80(plcd);
            break;
        default:
            break;
    }
}

void lcd_write_reg_data(lcd_io *lcdio, int len, ...)
{
    va_list args;

    if (len <= 0) {
        return;
    }

    va_start(args, len);

    lcd_write_reg(lcdio, (uint8_t)va_arg(args, int));

    for (int i = 1; i < len; i++) {
        lcd_write_byte(lcdio, (uint8_t)va_arg(args, int));
    }

    va_end(args);
}

void lcd_init_dev(lcd *plcd, lcd_type type, lcd_rotate rotate)
{
    uint16_t width;
    uint16_t height;

    /* 注意：例程把宽高写回共享的 lcd_hw 描述符；本工程固定 1.8 寸 + 90°，
     * 描述符按横屏 160x128 记录，宽高与显示一致。 */
    plcd->hw = lcd_hw_desc[type];

    switch (rotate) {
        case LCD_ROTATE_0:
        case LCD_ROTATE_180:
            width  = plcd->hw->height;
            height = plcd->hw->width;
            break;
        default:
            width  = plcd->hw->width;
            height = plcd->hw->height;
            break;
    }

    plcd->hw->width  = width;
    plcd->hw->height = height;
    plcd->hw->rotate = rotate;
    lcd_set_font(plcd, FONT_DEFAULT, GBLUE, BLACK);

    lcd_init_hw(plcd);
    lcd_clear(plcd, BLACK);
}

void lcd_clear(lcd *plcd, uint16_t color)
{
    lcd_fill(plcd, 0, 0, (uint16_t)(plcd->hw->width - 1U), (uint16_t)(plcd->hw->height - 1U), color);
}

void lcd_draw_point(lcd *plcd, uint16_t x, uint16_t y, uint16_t color)
{
    lcd_set_address(plcd, x, y, x, y);
    lcd_write_halfword(plcd->io, color);
}

void lcd_fill(lcd *plcd, uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t color)
{
    uint16_t width;
    uint16_t height;

    if ((x2 < x1) || (y2 < y1)) {
        return;
    }

    width  = (uint16_t)(x2 - x1 + 1U);
    height = (uint16_t)(y2 - y1 + 1U);

    color = (uint16_t)((color << 8) | (color >> 8));

    if (plcd->line_buffer == NULL) {
        for (uint16_t i = 0; i < height; i++) {
            for (uint16_t j = 0; j < width; j++) {
                lcd_draw_point(plcd, (uint16_t)(x1 + j), (uint16_t)(y1 + i), color);
            }
        }
        return;
    }

    for (uint16_t i = 0; i < width; i++) {
        plcd->line_buffer[i] = color;
    }

    lcd_set_address(plcd, x1, y1, x2, y2);
    for (uint16_t i = 0; i < height; i++) {
        lcd_write_bulk(plcd->io, (const uint8_t *)&plcd->line_buffer[0], (uint32_t)width * 2U);
    }
}

/* x1, y1: 起点坐标；x2, y2: 终点坐标 */
void lcd_draw_line(lcd *plcd, uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t color)
{
    int xerr = 0;
    int yerr = 0;
    int delta_x;
    int delta_y;
    int distance;
    int incx;
    int incy;
    int pos_x = x1;
    int pos_y = y1;

    delta_x = (int)x2 - (int)x1;
    delta_y = (int)y2 - (int)y1;

    if (delta_x > 0) {
        incx = 1;
    } else if (delta_x == 0) {
        incx = 0;
    } else {
        incx = -1;
        delta_x = -delta_x;
    }

    if (delta_y > 0) {
        incy = 1;
    } else if (delta_y == 0) {
        incy = 0;
    } else {
        incy = -1;
        delta_y = -delta_y;
    }

    distance = (delta_x > delta_y) ? delta_x : delta_y;

    for (int i = 0; i <= distance + 1; i++) {
        lcd_draw_point(plcd, (uint16_t)pos_x, (uint16_t)pos_y, color);
        xerr += delta_x;
        yerr += delta_y;
        if (xerr > distance) {
            xerr -= distance;
            pos_x += incx;
        }
        if (yerr > distance) {
            yerr -= distance;
            pos_y += incy;
        }
    }
}

void lcd_draw_rectangle(lcd *plcd, uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t color)
{
    lcd_draw_line(plcd, x1, y1, x2, y1, color);
    lcd_draw_line(plcd, x1, y1, x1, y2, color);
    lcd_draw_line(plcd, x1, y2, x2, y2, color);
    lcd_draw_line(plcd, x2, y1, x2, y2, color);
}

void lcd_set_font(lcd *plcd, font_type type, uint16_t front_color, uint16_t back_color)
{
    if (type > FONT_MAX) {
        type = FONT_DEFAULT;
    }

    plcd->font = lcd_fonts[type];
    plcd->font.front_color = front_color;
    plcd->font.back_color  = back_color;
}

/* 在指定位置显示一个字符 */
void lcd_show_char(lcd *plcd, uint16_t x, uint16_t y, uint16_t chr)
{
    uint8_t width = 0;

    if ((chr < (uint16_t)' ') || (chr > (uint16_t)'~')) {
        chr = (uint16_t)' ';
    }
    chr = (uint16_t)(chr - (uint16_t)' ');

    if ((x > (uint16_t)(plcd->hw->width - plcd->font.width)) ||
        (y > (uint16_t)(plcd->hw->height - plcd->font.height))) {
        return;
    }

    lcd_set_address(plcd, x, y, (uint16_t)(x + plcd->font.width - 1U),
                    (uint16_t)(y + plcd->font.height - 1U));

    for (uint16_t idx = 0; idx < plcd->font.bytes; idx++) {
        uint8_t data = plcd->font.addr[chr * plcd->font.bytes + idx];
        for (int pixel = 0; pixel < 8; pixel++) {
            if ((data & 0x01U) != 0U) {
                lcd_write_halfword(plcd->io, plcd->font.front_color);
            } else {
                lcd_write_halfword(plcd->io, plcd->font.back_color);
            }
            data = (uint8_t)(data >> 1);

            width++;
            if (width == (uint8_t)plcd->font.width) {
                width = 0;
                break;
            }
        }
    }
}

/* p: 字符串起始地址 */
void lcd_show_string(lcd *plcd, uint16_t x, uint16_t y, const char *p)
{
    while (*p != '\0') {
        if (x > (uint16_t)(plcd->hw->width - plcd->font.width)) {
            x = 0;
            y = (uint16_t)(y + plcd->font.height);
        }

        lcd_show_char(plcd, x, y, (uint16_t)(uint8_t)*p);
        p++;
        x = (uint16_t)(x + plcd->font.width);
    }
}

void lcd_print(lcd *plcd, uint16_t x, uint16_t y, const char *fmt, ...)
{
    char buffer[128] = {0};
    va_list ap;

    va_start(ap, fmt);
    (void)vsnprintf(buffer, sizeof(buffer), fmt, ap);
    va_end(ap);

    lcd_show_string(plcd, x, y, buffer);
}

/**
 * @brief 显示图片（RGB565 原始数据）。
 * @param length 本工程按 width x height 计算字节数，无需单独传长度。
 */
void lcd_show_picture(lcd *plcd, uint16_t x, uint16_t y, uint16_t width, uint16_t height,
                      const uint8_t *pic)
{
    lcd_set_address(plcd, x, y, (uint16_t)(x + width - 1U), (uint16_t)(y + height - 1U));
    lcd_write_bulk(plcd->io, pic, (uint32_t)width * (uint32_t)height * 2U);
}
