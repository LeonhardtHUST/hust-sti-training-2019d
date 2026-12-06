#!/usr/bin/env bash
# 生成 docs/images/fault-matrix/ 下的 16 个故障 TFT 页面与 4x4 拼图。
#
# 这些图不是实拍：它们用 tests/host/test_ui_render.c 把当前固件 ui.c 的
# 故障页渲染到 160x128 RGB565 缓冲，再转成 PNG。故障特征取自
# docs/DUT-ANALYSIS.md 的 ngspice 标称表，用于文档/评审演示。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="$ROOT/docs/images/fault-matrix"
BUILD="$(mktemp -d "${TMPDIR:-/tmp}/fault-matrix.XXXXXX")"
trap 'rm -rf "$BUILD"' EXIT HUP INT TERM

mkdir -p "$OUT"
rm -f "$OUT"/*.ppm "$OUT"/*.png

CC=${CC:-gcc}
CFLAGS="-std=c11 -Wall -Wextra -Werror -I$ROOT/tests/host/stub -I$ROOT/Core/Inc -I$ROOT/app/inc"

"$CC" $CFLAGS -c "$ROOT/app/src/lcd_core.c" -o "$BUILD/lcd_core.o"
"$CC" $CFLAGS \
    "$ROOT/tests/host/test_ui_render.c" \
    "$ROOT/Core/Src/ui.c" \
    "$ROOT/app/src/lcd_font.c" \
    "$ROOT/app/src/ui_text.c" \
    "$ROOT/app/src/ui_font_pack.c" \
    "$ROOT/app/src/bode_fit.c" \
    "$BUILD/lcd_core.o" -lm -o "$BUILD/test_ui_render"

"$BUILD/test_ui_render" --fault-matrix "$BUILD"

for ppm in "$BUILD"/*.ppm; do
    convert "$ppm" "${ppm%.ppm}.png"
    mv "${ppm%.ppm}.png" "$OUT/"
done

montage \
    -background '#0b1424' \
    -fill '#e2e8f0' \
    -font DejaVu-Sans \
    -pointsize 11 \
    -label '%t' \
    "$OUT"/[0-9][0-9]-*.png \
    -tile 4x4 \
    -geometry 160x128+8+8 \
    "$OUT/fault-matrix.png"

echo "wrote $OUT/fault-matrix.png"
