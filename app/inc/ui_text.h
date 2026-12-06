/**
 * @file    ui_text.h
 * @brief   RGB565 画布上的抗锯齿 / 次像素文字绘制。
 *
 * @note    本模块不依赖 HAL、LCD 驱动或动态内存，可在主机上把同一份
 *          ui_font_pack 渲染到内存缓冲区做 L2 预览。字库默认是 FreeType
 *          1x hinted 8-bit 灰度，避免 114 PPI 下的子像素色边。位图由
 *          scripts/gen_font.py 在构建期从 HarmonyOS Sans SC /
 *          JetBrains Maple Mono 子集化并光栅化。
 */

#ifndef UI_TEXT_H
#define UI_TEXT_H

#include <stdbool.h>
#include <stdint.h>

#include "ui_font_pack.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 次像素顺序；0 = RGB 条纹，1 = BGR 条纹。 */
#ifndef UI_SUBPIXEL_ORDER
#define UI_SUBPIXEL_ORDER 0
#endif

/** @brief 1 = 二值化（无灰边，适合低 PPI）；0 = 灰度抗锯齿。 */
#ifndef UI_TEXT_MONOCHROME
#define UI_TEXT_MONOCHROME 0
#endif

/** @brief 二值化阈值：alpha >= 该值写前景，否则写背景。 */
#ifndef UI_TEXT_MONO_THRESHOLD
#define UI_TEXT_MONO_THRESHOLD 96
#endif

/** @brief 1 = 次像素渲染；0 = 灰度抗锯齿。
 *  当前字库 format=0（FreeType 1x hinted 8-bit grayscale），该开关只对
 *  format=1 的 LCD 字库有效；1.8 寸 160x128 约 114 PPI 默认用灰度。 */
#ifndef UI_TEXT_SUBPIXEL
#define UI_TEXT_SUBPIXEL 0
#endif

/**
 * @brief 绘制一行 UTF-8 文本。
 * @param[in,out] fb       RGB565 画布，按行优先
 * @param[in]     fb_w    画布宽（像素）
 * @param[in]     fb_h    画布高（像素）
 * @param[in]     x,y     文本左上角
 * @param[in]     text    UTF-8 文本
 * @param[in]     face    NULL = ASCII 用 mono、非 ASCII 用 text；
 *                        否则强制使用给定字体
 * @param[in]     color   前景 RGB565
 * @param[in]     subpixel true = RGB 次像素；false = 灰度抗锯齿
 * @return 文本的像素宽度；参数非法返回 0
 */
uint16_t ui_text_draw(uint16_t *fb, uint16_t fb_w, uint16_t fb_h, int x, int y,
                      const char *text, const ui_font_face_t *face,
                      uint16_t color, bool subpixel);

/** @brief 与 ui_text_draw 相同的混排规则，只计算宽度。 */
uint16_t ui_text_width(const char *text, const ui_font_face_t *face);

/** @brief 取字体中一个码点的字形；face 为 NULL 时按混排规则选择。 */
const ui_glyph_t *ui_text_glyph(uint32_t codepoint, const ui_font_face_t *face);

#ifdef __cplusplus
}
#endif

#endif /* UI_TEXT_H */
