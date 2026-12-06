#!/usr/bin/env bash
# 生成 docs/images/ui-matrix/ 下的全部 TFT 页面矩阵：
#   fault/    16 个故障诊断页
#   result/   16 个单次采集结果页
#   bode/     16 个 Bode 页（含拟合曲线）
#   summary/  16 个扫频摘要页
#   shared/   就绪/进度/双击/拟合高亮/5 个错误页
#
# 这些图用当前固件的 Core/Src/ui.c 在主机渲染，不是实拍；故障特征取自
# docs/DUT-ANALYSIS.md 的 ngspice 标称表。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="$ROOT/docs/images/ui-matrix"
BUILD="$(mktemp -d "${TMPDIR:-/tmp}/ui-matrix.XXXXXX")"
trap 'rm -rf "$BUILD"' EXIT HUP INT TERM

rm -rf "$OUT"
mkdir -p "$OUT/fault" "$OUT/result" "$OUT/bode" "$OUT/summary" "$OUT/shared"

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

"$BUILD/test_ui_render" --fault-matrix "$OUT/fault"
"$BUILD/test_ui_render" --ui-matrix "$OUT"

find "$OUT" -name '*.ppm' -print0 | while IFS= read -r -d '' ppm; do
    convert "$ppm" "${ppm%.ppm}.png"
    rm -f "$ppm"
done

for dir in fault result bode summary; do
    montage \
        -background '#0b1424' -fill '#e2e8f0' -font DejaVu-Sans -pointsize 11 \
        -label '%t' "$OUT/$dir"/*.png \
        -tile 4x4 -geometry 160x128+8+8 \
        "$OUT/$dir-matrix.png"
done

montage \
    -background '#0b1424' -fill '#e2e8f0' -font DejaVu-Sans -pointsize 11 \
    -label '%t' "$OUT/shared"/*.png \
    -tile 3x3 -geometry 160x128+8+8 \
    "$OUT/shared-pages.png"

echo "wrote $OUT/{fault,result,bode,summary}-matrix.png and shared-pages.png"
