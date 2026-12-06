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

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

#include "lcd_st7789.h"
#include "ui_text.h"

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

/** @brief 测试/诊断钩子：生产环境为空，主机预览可覆盖以记录地址窗口。 */
__attribute__((weak)) void lcd_address_hook(uint16_t x0, uint16_t y0,
                                            uint16_t x1, uint16_t y1)
{
    (void)x0; (void)y0; (void)x1; (void)y1;
}

/**
 * @brief 设置起始 / 结束地址窗口。
 * @param x1,x2 列起始 / 结束地址
 * @param y1,y2 行起始 / 结束地址
 */
void lcd_set_address(lcd *plcd, uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2)
{
    lcd_address_hook(x1, y1, x2, y2);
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
    plcd->frame_buffer = NULL;
    plcd->batch = false;
    plcd->dirty = false;
    lcd_set_font(plcd, FONT_DEFAULT, GBLUE, BLACK);

    lcd_init_hw(plcd);
    lcd_clear(plcd, BLACK);
}

static uint16_t lcd_swap16(uint16_t value)
{
    return (uint16_t)((value << 8) | (value >> 8));
}

static void lcd_mark_dirty(lcd *plcd, int x0, int y0, int x1, int y1)
{
    if ((plcd->frame_buffer == NULL) || (plcd->hw == NULL)) {
        return;
    }
    const int width = (int)plcd->hw->width;
    const int height = (int)plcd->hw->height;
    if (x0 < 0) {
        x0 = 0;
    }
    if (y0 < 0) {
        y0 = 0;
    }
    if (x1 >= width) {
        x1 = width - 1;
    }
    if (y1 >= height) {
        y1 = height - 1;
    }
    if ((x0 > x1) || (y0 > y1)) {
        return;
    }

    if (!plcd->dirty) {
        plcd->dirty = true;
        plcd->dirty_x0 = (uint16_t)x0;
        plcd->dirty_y0 = (uint16_t)y0;
        plcd->dirty_x1 = (uint16_t)x1;
        plcd->dirty_y1 = (uint16_t)y1;
        return;
    }
    if ((uint16_t)x0 < plcd->dirty_x0) {
        plcd->dirty_x0 = (uint16_t)x0;
    }
    if ((uint16_t)y0 < plcd->dirty_y0) {
        plcd->dirty_y0 = (uint16_t)y0;
    }
    if ((uint16_t)x1 > plcd->dirty_x1) {
        plcd->dirty_x1 = (uint16_t)x1;
    }
    if ((uint16_t)y1 > plcd->dirty_y1) {
        plcd->dirty_y1 = (uint16_t)y1;
    }
}

static void lcd_flush_rect(lcd *plcd, uint16_t x0, uint16_t y0,
                           uint16_t x1, uint16_t y1)
{
    if ((plcd->frame_buffer == NULL) || (plcd->hw == NULL)) {
        return;
    }
    const uint16_t width = (uint16_t)(x1 - x0 + 1U);
    const uint16_t pitch = plcd->hw->width;
    lcd_set_address(plcd, x0, y0, x1, y1);

    if (plcd->line_buffer != NULL) {
        for (uint16_t y = y0; y <= y1; y++) {
            const uint16_t *source = &plcd->frame_buffer[(uint32_t)y * pitch + x0];
            for (uint16_t x = 0U; x < width; x++) {
                plcd->line_buffer[x] = lcd_swap16(source[x]);
            }
            lcd_write_bulk(plcd->io, (const uint8_t *)plcd->line_buffer,
                           (uint32_t)width * 2U);
        }
        return;
    }

    for (uint16_t y = y0; y <= y1; y++) {
        for (uint16_t x = x0; x <= x1; x++) {
            lcd_write_halfword(plcd->io, plcd->frame_buffer[(uint32_t)y * pitch + x]);
        }
    }
}

static void lcd_clear_rect_native(lcd *plcd, int x0, int y0, int x1, int y1,
                                  uint16_t color)
{
    if (plcd->frame_buffer == NULL) {
        return;
    }
    if (x0 < 0) {
        x0 = 0;
    }
    if (y0 < 0) {
        y0 = 0;
    }
    if (x1 >= (int)plcd->hw->width) {
        x1 = (int)plcd->hw->width - 1;
    }
    if (y1 >= (int)plcd->hw->height) {
        y1 = (int)plcd->hw->height - 1;
    }
    if ((x0 > x1) || (y0 > y1)) {
        return;
    }
    for (int y = y0; y <= y1; y++) {
        uint16_t *row = &plcd->frame_buffer[(uint32_t)y * plcd->hw->width + x0];
        for (int x = x0; x <= x1; x++) {
            *row++ = color;
        }
    }
    lcd_mark_dirty(plcd, x0, y0, x1, y1);
}

void lcd_set_frame_buffer(lcd *plcd, uint16_t *buffer)
{
    if (plcd == NULL) {
        return;
    }
    plcd->frame_buffer = buffer;
    plcd->batch = false;
    plcd->dirty = false;
    if (buffer != NULL) {
        lcd_mark_dirty(plcd, 0, 0, (int)plcd->hw->width - 1,
                       (int)plcd->hw->height - 1);
    }
}

void lcd_begin_batch(lcd *plcd)
{
    if (plcd != NULL) {
        plcd->batch = true;
    }
}

void lcd_end_batch(lcd *plcd)
{
    if (plcd != NULL) {
        plcd->batch = false;
        lcd_present(plcd);
    }
}

void lcd_present(lcd *plcd)
{
    if ((plcd == NULL) || (plcd->frame_buffer == NULL) || !plcd->dirty ||
        plcd->batch) {
        return;
    }
    lcd_flush_rect(plcd, plcd->dirty_x0, plcd->dirty_y0,
                   plcd->dirty_x1, plcd->dirty_y1);
    plcd->dirty = false;
}

static uint16_t lcd_blend565(uint16_t background, uint16_t foreground, uint8_t alpha)
{
    if (alpha == 0U) {
        return background;
    }
    if (alpha == 255U) {
        return foreground;
    }
    const int br = (background >> 11) & 0x1F;
    const int bg = (background >> 5) & 0x3F;
    const int bb = background & 0x1F;
    const int fr = (foreground >> 11) & 0x1F;
    const int fg = (foreground >> 5) & 0x3F;
    const int fb = foreground & 0x1F;
    const int r = br + ((fr - br) * (int)alpha) / 255;
    const int g = bg + ((fg - bg) * (int)alpha) / 255;
    const int b = bb + ((fb - bb) * (int)alpha) / 255;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static void lcd_blend_pixel(lcd *plcd, int x, int y, uint16_t color, uint8_t alpha)
{
    if ((plcd->frame_buffer == NULL) || (alpha == 0U) ||
        (x < 0) || (y < 0) || (x >= (int)plcd->hw->width) ||
        (y >= (int)plcd->hw->height)) {
        return;
    }
    const uint32_t index = (uint32_t)y * plcd->hw->width + (uint32_t)x;
    plcd->frame_buffer[index] = lcd_blend565(plcd->frame_buffer[index], color, alpha);
}

static void lcd_plot_endpoint(lcd *plcd, bool steep, int x, int y,
                              uint16_t color, uint8_t alpha)
{
    if (steep) {
        lcd_blend_pixel(plcd, y, x, color, alpha);
    } else {
        lcd_blend_pixel(plcd, x, y, color, alpha);
    }
}

/** @brief Xiaolin Wu 抗锯齿直线（帧缓冲模式）。 */
static void lcd_draw_line_aa_impl(lcd *plcd, int x0, int y0, int x1, int y1,
                                  uint16_t color)
{
    const bool steep = abs(y1 - y0) > abs(x1 - x0);
    if (steep) {
        int swap = x0; x0 = y0; y0 = swap;
        swap = x1; x1 = y1; y1 = swap;
    }
    if (x0 > x1) {
        int swap = x0; x0 = x1; x1 = swap;
        swap = y0; y0 = y1; y1 = swap;
    }

    const int dx = x1 - x0;
    const float gradient = (dx == 0) ? 1.0f : (float)(y1 - y0) / (float)dx;
    const float y_start = (float)y0;

    int xpxl1 = x0;
    int ypxl1 = (int)floorf(y_start);
    const float frac1 = y_start - (float)ypxl1;
    const uint8_t a1 = (uint8_t)((1.0f - frac1) * 255.0f + 0.5f);
    const uint8_t a2 = (uint8_t)(frac1 * 255.0f + 0.5f);
    lcd_plot_endpoint(plcd, steep, xpxl1, ypxl1, color, a1);
    lcd_plot_endpoint(plcd, steep, xpxl1, ypxl1 + 1, color, a2);

    float intery = y_start + gradient;
    for (int x = xpxl1 + 1; x < x1; x++) {
        const int y = (int)floorf(intery);
        const float frac = intery - (float)y;
        const uint8_t alpha_low = (uint8_t)((1.0f - frac) * 255.0f + 0.5f);
        const uint8_t alpha_high = (uint8_t)(frac * 255.0f + 0.5f);
        lcd_plot_endpoint(plcd, steep, x, y, color, alpha_low);
        lcd_plot_endpoint(plcd, steep, x, y + 1, color, alpha_high);
        intery += gradient;
    }

    int xpxl2 = x1;
    int ypxl2 = (int)floorf((float)y1);
    const float frac2 = (float)y1 - (float)ypxl2;
    const uint8_t a3 = (uint8_t)((1.0f - frac2) * 255.0f + 0.5f);
    const uint8_t a4 = (uint8_t)(frac2 * 255.0f + 0.5f);
    lcd_plot_endpoint(plcd, steep, xpxl2, ypxl2, color, a3);
    lcd_plot_endpoint(plcd, steep, xpxl2, ypxl2 + 1, color, a4);
}

void lcd_clear(lcd *plcd, uint16_t color)
{
    lcd_fill(plcd, 0, 0, (uint16_t)(plcd->hw->width - 1U), (uint16_t)(plcd->hw->height - 1U), color);
}

void lcd_draw_point(lcd *plcd, uint16_t x, uint16_t y, uint16_t color)
{
    if (plcd->frame_buffer != NULL) {
        if ((x >= plcd->hw->width) || (y >= plcd->hw->height)) {
            return;
        }
        plcd->frame_buffer[(uint32_t)y * plcd->hw->width + x] = color;
        lcd_mark_dirty(plcd, x, y, x, y);
        lcd_present(plcd);
        return;
    }
    lcd_set_address(plcd, x, y, x, y);
    lcd_write_halfword(plcd->io, color);
}

void lcd_fill(lcd *plcd, uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t color)
{
    if ((x2 < x1) || (y2 < y1)) {
        return;
    }
    if (x2 >= plcd->hw->width) {
        x2 = (uint16_t)(plcd->hw->width - 1U);
    }
    if (y2 >= plcd->hw->height) {
        y2 = (uint16_t)(plcd->hw->height - 1U);
    }

    if (plcd->frame_buffer != NULL) {
        for (uint16_t y = y1; y <= y2; y++) {
            uint16_t *row = &plcd->frame_buffer[(uint32_t)y * plcd->hw->width + x1];
            for (uint16_t x = x1; x <= x2; x++) {
                *row++ = color;
            }
        }
        lcd_mark_dirty(plcd, x1, y1, x2, y2);
        lcd_present(plcd);
        return;
    }

    const uint16_t width = (uint16_t)(x2 - x1 + 1U);
    const uint16_t height = (uint16_t)(y2 - y1 + 1U);
    color = lcd_swap16(color);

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
    if (plcd->frame_buffer != NULL) {
        int x0 = (int)x1;
        int y0 = (int)y1;
        const int x1i = (int)x2;
        const int y1i = (int)y2;
        const int dx = abs(x1i - x0);
        const int sx = (x0 < x1i) ? 1 : -1;
        const int dy = -abs(y1i - y0);
        const int sy = (y0 < y1i) ? 1 : -1;
        int err = dx + dy;
        const uint16_t pitch = plcd->hw->width;
        for (;;) {
            if ((x0 >= 0) && (y0 >= 0) && (x0 < (int)plcd->hw->width) &&
                (y0 < (int)plcd->hw->height)) {
                plcd->frame_buffer[(uint32_t)y0 * pitch + (uint16_t)x0] = color;
            }
            if ((x0 == x1i) && (y0 == y1i)) {
                break;
            }
            const int e2 = 2 * err;
            if (e2 >= dy) {
                err += dy;
                x0 += sx;
            }
            if (e2 <= dx) {
                err += dx;
                y0 += sy;
            }
        }
        const int min_x = ((int)x1 < (int)x2) ? (int)x1 : (int)x2;
        const int max_x = ((int)x1 > (int)x2) ? (int)x1 : (int)x2;
        const int min_y = ((int)y1 < (int)y2) ? (int)y1 : (int)y2;
        const int max_y = ((int)y1 > (int)y2) ? (int)y1 : (int)y2;
        lcd_mark_dirty(plcd, min_x, min_y, max_x, max_y);
        lcd_present(plcd);
        return;
    }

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

void lcd_draw_line_aa(lcd *plcd, uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2,
                      uint16_t color)
{
    if (plcd->frame_buffer == NULL) {
        lcd_draw_line(plcd, x1, y1, x2, y2, color);
        return;
    }
    lcd_draw_line_aa_impl(plcd, (int)x1, (int)y1, (int)x2, (int)y2, color);
    const int min_x = ((int)x1 < (int)x2) ? (int)x1 : (int)x2;
    const int max_x = ((int)x1 > (int)x2) ? (int)x1 : (int)x2;
    const int min_y = ((int)y1 < (int)y2) ? (int)y1 : (int)y2;
    const int max_y = ((int)y1 > (int)y2) ? (int)y1 : (int)y2;
    lcd_mark_dirty(plcd, min_x, min_y, max_x + 1, max_y + 1);
    lcd_present(plcd);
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

static bool lcd_font_is_ui(font_type type)
{
    return (type == FONT_UI_MONO) || (type == FONT_UI_TEXT);
}

static const ui_font_face_t *lcd_face_for_font(const lcd *plcd)
{
    return (plcd->font.type == FONT_UI_TEXT) ? &ui_font_text : NULL;
}

/* 在指定位置显示一个字符（ASCII；中文请用 lcd_show_string / lcd_show_text） */
void lcd_show_char(lcd *plcd, uint16_t x, uint16_t y, uint16_t chr)
{
    if (lcd_font_is_ui(plcd->font.type)) {
        if (plcd->frame_buffer == NULL) {
            return;
        }
        char text[2] = {(char)((chr < 0x20U || chr > 0x7EU) ? ' ' : chr), '\0'};
        const ui_font_face_t *face = lcd_face_for_font(plcd);
        const uint16_t width = ui_text_width(text, face);
        lcd_clear_rect_native(plcd, (int)x, (int)y,
                              (int)x + (int)width - 1,
                              (int)y + plcd->font.height - 1,
                              plcd->font.back_color);
        (void)ui_text_draw(plcd->frame_buffer, plcd->hw->width, plcd->hw->height,
                           (int)x, (int)y, text, face, plcd->font.front_color, (UI_TEXT_SUBPIXEL != 0));
        lcd_mark_dirty(plcd, x, y, (int)x + (int)width - 1,
                       (int)y + plcd->font.height - 1);
        lcd_present(plcd);
        return;
    }

    uint8_t width = 0;

    if ((chr < (uint16_t)' ') || (chr > (uint16_t)'~')) {
        chr = (uint16_t)' ';
    }
    chr = (uint16_t)(chr - (uint16_t)' ');

    if ((x > (uint16_t)(plcd->hw->width - plcd->font.width)) ||
        (y > (uint16_t)(plcd->hw->height - plcd->font.height))) {
        return;
    }

    if (plcd->frame_buffer != NULL) {
        const uint16_t pitch = plcd->hw->width;
        const uint16_t bytes_per_row = (uint16_t)((plcd->font.width + 7U) / 8U);
        uint16_t column = 0U;
        uint16_t row = 0U;
        for (uint16_t idx = 0; idx < plcd->font.bytes; idx++) {
            uint8_t data = plcd->font.addr[chr * plcd->font.bytes + idx];
            for (int pixel = 0; pixel < 8; pixel++) {
                const uint16_t px = (uint16_t)(x + column);
                const uint16_t py = (uint16_t)(y + row);
                if ((px < plcd->hw->width) && (py < plcd->hw->height)) {
                    plcd->frame_buffer[(uint32_t)py * pitch + px] =
                        ((data & 0x01U) != 0U) ? plcd->font.front_color
                                              : plcd->font.back_color;
                }
                data = (uint8_t)(data >> 1);
                column++;
                if (column == plcd->font.width) {
                    column = 0U;
                    break;
                }
            }
            if ((uint16_t)(idx + 1U) % bytes_per_row == 0U) {
                row++;
            }
        }
        lcd_mark_dirty(plcd, x, y, (int)x + plcd->font.width - 1,
                       (int)y + plcd->font.height - 1);
        lcd_present(plcd);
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

/* p: UTF-8 字符串起始地址；ASCII 用等宽字体，中文用 HarmonyOS */
void lcd_show_string(lcd *plcd, uint16_t x, uint16_t y, const char *p)
{
    if (p == NULL) {
        return;
    }

    if (lcd_font_is_ui(plcd->font.type)) {
        if ((plcd->frame_buffer == NULL) || (y >= plcd->hw->height)) {
            return;
        }
        const ui_font_face_t *face = lcd_face_for_font(plcd);
        const uint16_t width = ui_text_width(p, face);
        lcd_clear_rect_native(plcd, (int)x, (int)y,
                              (int)x + (int)width - 1,
                              (int)y + plcd->font.height - 1,
                              plcd->font.back_color);
        (void)ui_text_draw(plcd->frame_buffer, plcd->hw->width, plcd->hw->height,
                           (int)x, (int)y, p, face, plcd->font.front_color, (UI_TEXT_SUBPIXEL != 0));
        lcd_mark_dirty(plcd, x, y, (int)x + (int)width - 1,
                       (int)y + plcd->font.height - 1);
        lcd_present(plcd);
        return;
    }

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

void lcd_show_text(lcd *plcd, uint16_t x, uint16_t y, const char *text)
{
    if ((plcd == NULL) || (text == NULL) || (plcd->frame_buffer == NULL)) {
        return;
    }
    const uint16_t width = ui_text_width(text, &ui_font_text);
    lcd_clear_rect_native(plcd, (int)x, (int)y,
                          (int)x + (int)width - 1,
                          (int)y + ui_font_text.height - 1,
                          plcd->font.back_color);
    (void)ui_text_draw(plcd->frame_buffer, plcd->hw->width, plcd->hw->height,
                       (int)x, (int)y, text, &ui_font_text,
                       plcd->font.front_color, (UI_TEXT_SUBPIXEL != 0));
    lcd_mark_dirty(plcd, x, y, (int)x + (int)width - 1,
                   (int)y + ui_font_text.height - 1);
    lcd_present(plcd);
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
    if (plcd->frame_buffer != NULL) {
        const uint16_t *source = (const uint16_t *)pic;
        for (uint16_t row = 0U; row < height; row++) {
            for (uint16_t col = 0U; col < width; col++) {
                const uint16_t px = (uint16_t)(x + col);
                const uint16_t py = (uint16_t)(y + row);
                if ((px < plcd->hw->width) && (py < plcd->hw->height)) {
                    plcd->frame_buffer[(uint32_t)py * plcd->hw->width + px] =
                        source[(uint32_t)row * width + col];
                }
            }
        }
        lcd_mark_dirty(plcd, x, y, (int)x + (int)width - 1,
                       (int)y + (int)height - 1);
        lcd_present(plcd);
        return;
    }
    lcd_set_address(plcd, x, y, (uint16_t)(x + width - 1U), (uint16_t)(y + height - 1U));
    lcd_write_bulk(plcd->io, pic, (uint32_t)width * (uint32_t)height * 2U);
}
