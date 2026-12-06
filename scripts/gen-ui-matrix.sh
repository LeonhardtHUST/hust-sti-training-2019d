#!/usr/bin/env bash
# 生成 docs/images/ui-matrix/ 下的结果页、Bode、摘要和共享页面。
#
# 这些图用当前固件的 Core/Src/ui.c 在主机渲染，不是实拍；故障特征取自
# docs/DUT-ANALYSIS.md 的 ngspice 标称表。故障诊断页矩阵另见
# scripts/gen-fault-matrix.sh 与 docs/FAULT-MATRIX.md。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="$ROOT/docs/images/ui-matrix"
BUILD="$(mktemp -d "${TMPDIR:-/tmp}/ui-matrix.XXXXXX")"
trap 'rm -rf "$BUILD"' EXIT HUP INT TERM

rm -rf "$OUT"
mkdir -p "$OUT/result" "$OUT/bode" "$OUT/summary" "$OUT/shared"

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

"$BUILD/test_ui_render" --ui-matrix "$OUT"

find "$OUT" -name '*.ppm' -print0 | while IFS= read -r -d '' ppm; do
    convert "$ppm" "${ppm%.ppm}.png"
    rm -f "$ppm"
done

for dir in result bode summary; do
    montage \
        -background '#0b1424' -fill '#e2e8f0' -font DejaVu-Sans -pointsize 11 \
        -label '%t' "$OUT/$dir"/*.png \
        -tile 4x4 -geometry 160x128+8+8 \
        "$OUT/$dir-matrix.png"
done

montage \
    -background '#0b1424' -fill '#e2e8f0' -font DejaVu-Sans -pointsize 11 \
    -label '%t' "$OUT/shared"/*.png \
    -tile 4x2 -geometry 160x128+8+8 \
    "$OUT/shared-pages.png"

echo "wrote $OUT/result-matrix.png, bode-matrix.png, summary-matrix.png, shared-pages.png"
