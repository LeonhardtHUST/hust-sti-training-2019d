/**
 * @file    ui_text.c
 * @brief   灰度/次像素文字渲染（RGB565、纯计算）。
 */

#include <stddef.h>

#include "ui_text.h"

/** @brief UTF-8 解码；非法序列返回 0xFFFD 并前进一个字节。 */
static uint32_t utf8_next(const char **cursor)
{
    const unsigned char *text = (const unsigned char *)*cursor;
    if (*text == 0U) {
        return 0U;
    }
    if (text[0] < 0x80U) {
        *cursor += 1;
        return text[0];
    }
    if ((text[0] & 0xE0U) == 0xC0U) {
        if ((text[1] & 0xC0U) != 0x80U) {
            *cursor += 1;
            return 0xFFFDU;
        }
        *cursor += 2;
        return ((uint32_t)(text[0] & 0x1FU) << 6) | (uint32_t)(text[1] & 0x3FU);
    }
    if ((text[0] & 0xF0U) == 0xE0U) {
        if (((text[1] & 0xC0U) != 0x80U) || ((text[2] & 0xC0U) != 0x80U)) {
            *cursor += 1;
            return 0xFFFDU;
        }
        *cursor += 3;
        return ((uint32_t)(text[0] & 0x0FU) << 12) |
               ((uint32_t)(text[1] & 0x3FU) << 6) |
               (uint32_t)(text[2] & 0x3FU);
    }
    if ((text[0] & 0xF8U) == 0xF0U) {
        if (((text[1] & 0xC0U) != 0x80U) || ((text[2] & 0xC0U) != 0x80U) ||
            ((text[3] & 0xC0U) != 0x80U)) {
            *cursor += 1;
            return 0xFFFDU;
        }
        *cursor += 4;
        return ((uint32_t)(text[0] & 0x07U) << 18) |
               ((uint32_t)(text[1] & 0x3FU) << 12) |
               ((uint32_t)(text[2] & 0x3FU) << 6) |
               (uint32_t)(text[3] & 0x3FU);
    }
    *cursor += 1;
    return 0xFFFDU;
}

const ui_glyph_t *ui_text_glyph(uint32_t codepoint, const ui_font_face_t *face)
{
    if (face != NULL) {
        return ui_font_lookup(face, codepoint);
    }
    const ui_font_face_t *selected = (codepoint < 0x80U) ? &ui_font_mono : &ui_font_text;
    const ui_glyph_t *glyph = ui_font_lookup(selected, codepoint);
    if ((glyph == NULL) && (selected != &ui_font_mono)) {
        glyph = ui_font_lookup(&ui_font_mono, '?');
    }
    return glyph;
}

uint16_t ui_text_width(const char *text, const ui_font_face_t *face)
{
    if (text == NULL) {
        return 0U;
    }
    uint32_t width = 0U;
    const char *cursor = text;
    for (;;) {
        const uint32_t codepoint = utf8_next(&cursor);
        if (codepoint == 0U) {
            break;
        }
        const ui_glyph_t *glyph = ui_text_glyph(codepoint, face);
        if (glyph != NULL) {
            width += glyph->advance;
        }
    }
    return (width > 0xFFFFU) ? 0xFFFFU : (uint16_t)width;
}

static bool face_bit_mono(const ui_font_face_t *face, const ui_glyph_t *glyph,
                          uint16_t row, uint16_t column)
{
    const uint16_t stride = (uint16_t)((glyph->width + 7U) / 8U);
    const uint32_t index = (uint32_t)glyph->offset +
                           (uint32_t)row * stride + column / 8U;
    if (index >= (uint32_t)glyph->offset + glyph->size) {
        return false;
    }
    const uint8_t byte = face->bitmap[index];
    return ((byte >> (7U - (column & 7U))) & 1U) != 0U;
}

static uint8_t face_alpha_gray(const ui_font_face_t *face,
                               const ui_glyph_t *glyph,
                               uint16_t row, uint16_t column)
{
    const uint32_t index = (uint32_t)glyph->offset +
                           (uint32_t)row * glyph->width + column;
    if (index >= (uint32_t)glyph->offset + glyph->size) {
        return 0U;
    }
    return face->bitmap[index];
}

static uint8_t face_alpha(const ui_font_face_t *face, const ui_glyph_t *glyph,
                          uint16_t subpixel_index)
{
    const uint16_t row_width = (uint16_t)(glyph->width * 3U);
    const uint16_t bytes_per_row = (uint16_t)((row_width + 1U) / 2U);
    const uint16_t row = (uint16_t)(subpixel_index / row_width);
    const uint16_t column = (uint16_t)(subpixel_index % row_width);
    const uint16_t byte_index = (uint16_t)(glyph->offset + row * bytes_per_row + column / 2U);
    if (byte_index >= (uint16_t)(glyph->offset + glyph->size)) {
        return 0U;
    }
    const uint8_t packed = face->bitmap[byte_index];
    const uint8_t nibble = ((column & 1U) == 0U) ? (uint8_t)(packed >> 4)
                                                : (uint8_t)(packed & 0x0FU);
    return (uint8_t)(nibble * 17U);
}

static uint16_t pack565(uint16_t r, uint16_t g, uint16_t b)
{
    return (uint16_t)(((r & 0x1FU) << 11) | ((g & 0x3FU) << 5) | (b & 0x1FU));
}

static uint16_t blend_channel(uint16_t background, uint16_t foreground,
                              uint16_t alpha, uint16_t maximum)
{
    if (alpha == 0U) {
        return background;
    }
    if (alpha >= 255U) {
        return foreground;
    }
    const int value = (int)background +
                      (((int)foreground - (int)background) * (int)alpha) / 255;
    if (value < 0) {
        return 0U;
    }
    if (value > (int)maximum) {
        return maximum;
    }
    return (uint16_t)value;
}

static uint16_t blend6(uint16_t background, uint16_t foreground, uint16_t alpha)
{
    if (alpha == 0U) {
        return background;
    }
    if (alpha >= 255U) {
        return foreground;
    }
    const int value = (int)background +
                      (((int)foreground - (int)background) * (int)alpha) / 255;
    if (value < 0) {
        return 0U;
    }
    if (value > 63) {
        return 63U;
    }
    return (uint16_t)value;
}

static uint16_t blend565(uint16_t background, uint16_t foreground,
                         uint16_t alpha_r, uint16_t alpha_g, uint16_t alpha_b)
{
    const uint16_t br = (uint16_t)((background >> 11) & 0x1FU);
    const uint16_t bg = (uint16_t)((background >> 5) & 0x3FU);
    const uint16_t bb = (uint16_t)(background & 0x1FU);
    const uint16_t fr = (uint16_t)((foreground >> 11) & 0x1FU);
    const uint16_t fg = (uint16_t)((foreground >> 5) & 0x3FU);
    const uint16_t fb = (uint16_t)(foreground & 0x1FU);

    const uint16_t r = blend_channel(br, fr, alpha_r, 31U);
    const uint16_t g = blend6(bg, fg, alpha_g);
    const uint16_t b = blend_channel(bb, fb, alpha_b, 31U);
    return pack565(r, g, b);
}

uint16_t ui_text_draw(uint16_t *fb, uint16_t fb_w, uint16_t fb_h, int x, int y,
                      const char *text, const ui_font_face_t *face,
                      uint16_t color, bool subpixel)
{
    if ((fb == NULL) || (text == NULL) || (fb_w == 0U) || (fb_h == 0U)) {
        return 0U;
    }

    const int origin_x = x;
    const char *cursor = text;
    for (;;) {
        const uint32_t codepoint = utf8_next(&cursor);
        if (codepoint == 0U) {
            break;
        }
        const ui_font_face_t *selected =
            (face != NULL) ? face
                           : ((codepoint < 0x80U) ? &ui_font_mono : &ui_font_text);
        const ui_glyph_t *glyph = ui_font_lookup(selected, codepoint);
        if (glyph == NULL) {
            glyph = ui_font_lookup(&ui_font_mono, '?');
            if (glyph == NULL) {
                continue;
            }
        }

        if ((y >= 0) && (y < (int)fb_h)) {
            for (uint8_t row = 0U; row < glyph->height; row++) {
                const int py = y + (int)row;
                if ((py < 0) || (py >= (int)fb_h)) {
                    continue;
                }
                for (uint8_t column = 0U; column < glyph->width; column++) {
                    const int px = x + (int)column;
                    if ((px < 0) || (px >= (int)fb_w)) {
                        continue;
                    }
                    const uint16_t index = (uint16_t)(py * (int)fb_w + px);
                    if (selected->format == 2U) {
                        if (face_bit_mono(selected, glyph, row, column)) {
                            fb[index] = color;
                        }
                        continue;
                    }
                    if (selected->format == 0U) {
                        uint16_t alpha =
                            face_alpha_gray(selected, glyph, row, column);
                        if (UI_TEXT_MONOCHROME != 0) {
                            alpha = (alpha >= UI_TEXT_MONO_THRESHOLD) ? 255U : 0U;
                        }
                        if (alpha != 0U) {
                            fb[index] = blend565(fb[index], color, alpha, alpha, alpha);
                        }
                        continue;
                    }
                    const uint16_t base =
                        (uint16_t)((uint16_t)row * (uint16_t)(glyph->width * 3U) +
                                   (uint16_t)(column * 3U));
                    uint16_t ar = face_alpha(selected, glyph, base);
                    uint16_t ag = face_alpha(selected, glyph, (uint16_t)(base + 1U));
                    uint16_t ab = face_alpha(selected, glyph, (uint16_t)(base + 2U));
                    if (!subpixel) {
                        const uint16_t average = (uint16_t)((ar + ag + ab) / 3U);
                        ar = average;
                        ag = average;
                        ab = average;
                    } else if (UI_SUBPIXEL_ORDER != 0) {
                        const uint16_t swap = ar;
                        ar = ab;
                        ab = swap;
                    }
                    if ((ar | ag | ab) == 0U) {
                        continue;
                    }
                    fb[index] = blend565(fb[index], color, ar, ag, ab);
                }
            }
        }
        x += glyph->advance;
    }
    return (uint16_t)(x - origin_x);
}
