#!/usr/bin/env python3
"""Generate the hinted mixed 1-bit/8-bit font pack used by the TFT UI.

Inputs:
  assets/fonts/HarmonyOS_Sans_SC_Medium_ui.ttf
  assets/fonts/JetBrainsMapleMono-Regular-latin.woff2
  assets/fonts/ui_chars.txt

Outputs:
  app/inc/ui_font_pack.h
  app/src/ui_font_pack.c

Rendering is done by FreeType at the final pixel size: the mono face uses
FT_LOAD_TARGET_MONO (1-bit, no gray edges), the Chinese/proportional face uses
FT_LOAD_TARGET_LIGHT (8-bit alpha).  This is deliberately not the old
"render at 3x and box-downsample" path: on a 114 PPI 1.8" panel the hinted
1x bitmap is sharper, and avoiding subpixel removes the RGB fringes from an
unconfirmed panel stripe order.

Subsetting is still done at build time with fontTools; only the kept
codepoints are rasterized into the image.
"""

from __future__ import annotations

import argparse
import pathlib
import sys

try:
    import freetype
    from fontTools import subset
    from fontTools.ttLib import TTFont
except Exception as exc:  # pragma: no cover - build-time tool
    print(f"gen_font: missing dependency: {exc}", file=sys.stderr)
    sys.exit(2)

ROOT = pathlib.Path(__file__).resolve().parent.parent
FONT_DIR = ROOT / "assets" / "fonts"
OUT_H = ROOT / "app" / "inc" / "ui_font_pack.h"
OUT_C = ROOT / "app" / "src" / "ui_font_pack.c"

CELL_H = 12

# (name, source, pixel size, baseline row, fixed advance or 0 for proportional)
FACES = [
    ("mono", FONT_DIR / "JetBrainsMapleMono-Regular-latin.woff2", 10, 9, 6,
     freetype.FT_LOAD_TARGET_MONO),
    ("text", FONT_DIR / "HarmonyOS_Sans_SC_Medium_ui.ttf", 12, 10, 0,
     freetype.FT_LOAD_TARGET_LIGHT),
]


def read_chars() -> list[int]:
    chars = {code for code in range(0x20, 0x7F)}
    extra = FONT_DIR / "ui_chars.txt"
    if extra.exists():
        for line in extra.read_text(encoding="utf-8").splitlines():
            line = line.split("#", 1)[0].strip()
            for ch in line:
                if 0x20 <= ord(ch) <= 0x10FFFF:
                    chars.add(ord(ch))
    return sorted(chars)


def subset_font(source: pathlib.Path, codepoints: list[int], out: pathlib.Path) -> pathlib.Path:
    font = TTFont(str(source))
    options = subset.Options()
    options.layout_features = ["*"]
    options.name_IDs = ["*"]
    options.notdef_outline = True
    options.recalc_bounds = True
    options.drop_tables += ["DSIG"]
    subsetter = subset.Subsetter(options=options)
    subsetter.populate(unicodes=codepoints)
    subsetter.subset(font)
    font.save(str(out))
    return out


def render_glyph_gray(face: freetype.Face, ch: str, size_px: int,
                      baseline_px: int, fixed_advance: int,
                      target: int) -> tuple[int, int, bytes]:
    """Return (pen advance, cell width, 8-bit grayscale bitmap)."""
    face.set_char_size(size_px * 64)
    face.load_char(ch, freetype.FT_LOAD_RENDER | target)
    glyph = face.glyph
    bitmap = glyph.bitmap

    advance = fixed_advance if fixed_advance > 0 else max(1, int(round(glyph.advance.x / 64)))
    left = glyph.bitmap_left
    shift = -left if left < 0 else 0
    cell_w = max(advance, shift + left + bitmap.width, 1)
    if fixed_advance == 0:
        advance = max(advance, cell_w)

    cell = bytearray(cell_w * CELL_H)
    top = baseline_px - glyph.bitmap_top
    if bitmap.buffer is not None:
        for row in range(bitmap.rows):
            py = top + row
            if py < 0 or py >= CELL_H:
                continue
            for col in range(bitmap.width):
                alpha = bitmap.buffer[row * bitmap.pitch + col]
                px = shift + left + col
                if alpha and 0 <= px < cell_w:
                    cell[py * cell_w + px] = alpha
    return advance, cell_w, bytes(cell)


def render_glyph_mono(face: freetype.Face, ch: str, size_px: int,
                      baseline_px: int, fixed_advance: int) -> tuple[int, int, bytes]:
    """Return (advance, cell width, 1-bit packed bitmap, MSB first)."""
    face.set_char_size(size_px * 64)
    face.load_char(ch, freetype.FT_LOAD_RENDER | freetype.FT_LOAD_TARGET_MONO)
    glyph = face.glyph
    bitmap = glyph.bitmap

    advance = fixed_advance if fixed_advance > 0 else max(1, int(round(glyph.advance.x / 64)))
    left = glyph.bitmap_left
    shift = -left if left < 0 else 0
    cell_w = max(advance, shift + left + bitmap.width, 1)
    if fixed_advance == 0:
        advance = max(advance, cell_w)

    stride = (cell_w + 7) // 8
    cell = bytearray(stride * CELL_H)
    top = baseline_px - glyph.bitmap_top
    mono = bitmap.pixel_mode == freetype.FT_PIXEL_MODE_MONO
    if bitmap.buffer is not None:
        for row in range(bitmap.rows):
            py = top + row
            if py < 0 or py >= CELL_H:
                continue
            for col in range(bitmap.width):
                if mono:
                    byte = bitmap.buffer[row * bitmap.pitch + col // 8]
                    bit = (byte >> (7 - (col % 8))) & 1
                else:
                    bit = 1 if bitmap.buffer[row * bitmap.pitch + col] >= 128 else 0
                px = shift + left + col
                if bit and 0 <= px < cell_w:
                    cell[py * stride + px // 8] |= 1 << (7 - (px % 8))
    return advance, cell_w, bytes(cell)


def custom_zero_mono() -> bytes:
    """A plain 6x8 oval zero: no slash, no dot, no horizontal bar."""
    rows = [
        ".####.",
        "#....#",
        "#....#",
        "#....#",
        "#....#",
        "#....#",
        "#....#",
        ".####.",
    ]
    cell = bytearray(6 * CELL_H)  # 1 byte per row, 6 bits used
    top = 1
    for row, pattern in enumerate(rows):
        value = 0
        for col, ch in enumerate(pattern):
            if ch == "#":
                value |= 1 << (7 - col)
        cell[(top + row)] = value
    return bytes(cell)


def emit_face(name: str, source: pathlib.Path, size_px: int, baseline_px: int,
              fixed_advance: int, target: int, codepoints: list[int],
              work: pathlib.Path) -> tuple[str, str]:
    subset_path = subset_font(source, codepoints, work / f"subset-{name}.ttf")
    face = freetype.Face(str(subset_path))
    glyphs = []
    blob = bytearray()
    mono = (target == freetype.FT_LOAD_TARGET_MONO)
    for cp in codepoints:
        ch = chr(cp)
        if mono:
            advance, width, data = render_glyph_mono(face, ch, size_px,
                                                      baseline_px, fixed_advance)
            if cp == 0x30:
                width = 6
                advance = 6
                data = custom_zero_mono()
        else:
            advance, width, data = render_glyph_gray(face, ch, size_px,
                                                      baseline_px, fixed_advance,
                                                      target)
        offset = len(blob)
        blob.extend(data)
        glyphs.append((cp, offset, len(data), width, advance))

    lines = [f"/* Generated by scripts/gen_font.py from {source.name}; do not edit. */",
             f"static const uint8_t s_{name}_bits[] = {{"]
    for index in range(0, len(blob), 16):
        chunk = blob[index:index + 16]
        lines.append("    " + ", ".join(f"0x{b:02X}" for b in chunk) + ",")
    lines.append("};")
    lines.append(f"static const ui_glyph_t s_{name}_glyphs[] = {{")
    for cp, offset, size, width, advance in glyphs:
        lines.append(f"    {{0x{cp:05X}u, {offset}u, {size}u, {width}u, {advance}u, {CELL_H}u}},")
    lines.append("};")
    face_def = (f"const ui_font_face_t ui_font_{name} = {{\n"
                f"    .glyphs = s_{name}_glyphs,\n"
                f"    .count = {len(glyphs)}u,\n"
                f"    .bitmap = s_{name}_bits,\n"
                f"    .height = {CELL_H}u,\n"
                f"    .default_advance = {fixed_advance if fixed_advance > 0 else 12}u,\n"
                f"    .format = {2 if mono else 0}u, /* 2 = 1-bit mono, 0 = 8-bit gray */\n"
                f"}};")
    return "\n".join(lines), face_def


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--check", action="store_true", help="only check generated files are current")
    args = parser.parse_args()

    codepoints = read_chars()
    work = ROOT / ".pio" / "font-work"
    work.mkdir(parents=True, exist_ok=True)

    sections = []
    faces = []
    for name, source, size_px, baseline_px, fixed_advance, target in FACES:
        face_cps = [cp for cp in codepoints if name != "mono" or cp < 0x7F]
        section, face = emit_face(name, source, size_px, baseline_px, fixed_advance,
                                  target, face_cps, work)
        sections.append(section)
        faces.append(face)

    header = """/* Generated by scripts/gen_font.py; do not edit. */
#ifndef UI_FONT_PACK_H
#define UI_FONT_PACK_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t codepoint;
    uint16_t offset;   /* byte offset in the face bitmap */
    uint16_t size;     /* bytes */
    uint8_t width;     /* bitmap width in pixels */
    uint8_t advance;   /* pen advance in pixels */
    uint8_t height;    /* cell height in pixels */
} ui_glyph_t;

typedef struct {
    const ui_glyph_t *glyphs;
    uint16_t count;
    const uint8_t *bitmap;
    uint8_t height;
    uint8_t default_advance;
    uint8_t format;    /* 0 = 8-bit gray; 1 = reserved LCD; 2 = 1-bit mono */
} ui_font_face_t;

extern const ui_font_face_t ui_font_mono;
extern const ui_font_face_t ui_font_text;

/** @brief Binary search a glyph; NULL when the face has no such codepoint. */
const ui_glyph_t *ui_font_lookup(const ui_font_face_t *face, uint32_t codepoint);

#ifdef __cplusplus
}
#endif

#endif /* UI_FONT_PACK_H */
"""
    source = ('#include "ui_font_pack.h"\n\n' + "\n\n".join(sections) + "\n\n" +
              "\n\n".join(faces) + """

const ui_glyph_t *ui_font_lookup(const ui_font_face_t *face, uint32_t codepoint)
{
    if ((face == NULL) || (face->glyphs == NULL) || (face->count == 0U)) {
        return NULL;
    }
    uint16_t lo = 0U;
    uint16_t hi = (uint16_t)(face->count - 1U);
    while (lo <= hi) {
        const uint16_t mid = (uint16_t)((lo + hi) / 2U);
        const uint32_t value = face->glyphs[mid].codepoint;
        if (value == codepoint) {
            return &face->glyphs[mid];
        }
        if (value < codepoint) {
            lo = (uint16_t)(mid + 1U);
        } else {
            if (mid == 0U) {
                break;
            }
            hi = (uint16_t)(mid - 1U);
        }
    }
    return NULL;
}
""")

    if args.check:
        ok = True
        for path, text in ((OUT_H, header), (OUT_C, source)):
            if not path.exists() or path.read_text(encoding="utf-8") != text:
                print(f"gen_font: {path.relative_to(ROOT)} is stale", file=sys.stderr)
                ok = False
        return 0 if ok else 1

    OUT_H.write_text(header, encoding="utf-8")
    OUT_C.write_text(source, encoding="utf-8")
    print(f"gen_font: wrote {OUT_H.relative_to(ROOT)} and {OUT_C.relative_to(ROOT)} "
          f"({len(codepoints)} codepoints)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
