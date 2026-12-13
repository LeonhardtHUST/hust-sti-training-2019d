#!/usr/bin/env bash
# 主机回归（L2）：编译并运行所有不依赖 HAL 的纯 C 测试。
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
BUILD=$(mktemp -d "${TMPDIR:-/tmp}/hust-sti-host-tests.XXXXXX")
trap 'rm -rf "$BUILD"' EXIT HUP INT TERM

CC=${CC:-gcc}
CFLAGS="-std=c11 -Wall -Wextra -Werror -I$ROOT/Core/Inc -I$ROOT/app/inc"

echo "== test_signal_analysis =="
"$CC" $CFLAGS "$ROOT/tests/host/test_signal_analysis.c" \
    "$ROOT/Core/Src/signal_analysis.c" "$ROOT/Core/Src/signal_math.c" \
    -lm -o "$BUILD/test_signal_analysis"
"$BUILD/test_signal_analysis"

echo "== test_tone_fit =="
"$CC" $CFLAGS "$ROOT/tests/host/test_tone_fit.c" "$ROOT/app/src/tone_fit.c" \
    "$ROOT/app/src/sample_plan.c" -lm -o "$BUILD/test_tone_fit"
"$BUILD/test_tone_fit"

echo "== test_dds =="
"$CC" $CFLAGS "$ROOT/tests/host/test_dds.c" "$ROOT/Core/Src/dds.c" \
    -lm -o "$BUILD/test_dds"
"$BUILD/test_dds"

echo "== test_dds_board =="
"$CC" -I"$ROOT/tests/host/stub" $CFLAGS -DXPULSE_DDS_ENABLED \
    "$ROOT/tests/host/test_dds_board.c" "$ROOT/app/src/dds_board.c" \
    "$ROOT/Core/Src/dds.c" -lm -o "$BUILD/test_dds_board"
"$BUILD/test_dds_board"

echo "== test_sweep_math =="
"$CC" $CFLAGS "$ROOT/tests/host/test_sweep_math.c" "$ROOT/app/src/sweep_math.c" \
    -lm -o "$BUILD/test_sweep_math"
"$BUILD/test_sweep_math"

echo "== test_measurement_state =="
"$CC" -std=c11 -Wall -Wextra -Werror \
    -I"$ROOT/tests/host/stub" -I"$ROOT/Core/Inc" -I"$ROOT/app/inc" \
    "$ROOT/tests/host/test_measurement_state.c" "$ROOT/Core/Src/measurement.c" \
    "$ROOT/app/src/sweep_math.c" "$ROOT/app/src/sample_plan.c" -lm -o "$BUILD/test_measurement_state"
"$BUILD/test_measurement_state"

echo "== test_host_link =="
"$CC" $CFLAGS "$ROOT/tests/host/test_host_link.c" "$ROOT/app/src/host_link.c" \
    -lm -o "$BUILD/test_host_link"
"$BUILD/test_host_link"

echo "== test_bode_fit =="
"$CC" $CFLAGS "$ROOT/tests/host/test_bode_fit.c" "$ROOT/app/src/bode_fit.c" \
    -lm -o "$BUILD/test_bode_fit"
"$BUILD/test_bode_fit"

echo "== test_ui_render =="
"$CC" -std=c11 -Wall -Wextra -Werror -I"$ROOT/tests/host/stub" \
    -I"$ROOT/Core/Inc" -I"$ROOT/app/inc" -c "$ROOT/app/src/lcd_core.c" \
    -o "$BUILD/lcd_core.o"
"$CC" -std=c11 -Wall -Wextra -Werror -I"$ROOT/tests/host/stub" \
    -I"$ROOT/Core/Inc" -I"$ROOT/app/inc" \
    "$ROOT/tests/host/test_ui_render.c" "$ROOT/Core/Src/ui.c" \
    "$ROOT/app/src/lcd_font.c" "$ROOT/app/src/ui_text.c" \
    "$ROOT/app/src/ui_font_pack.c" "$ROOT/app/src/bode_fit.c" \
    "$BUILD/lcd_core.o" -lm -o "$BUILD/test_ui_render"
"$BUILD/test_ui_render" "$BUILD"

echo "== test_fault_diag =="
"$CC" $CFLAGS "$ROOT/tests/host/test_fault_diag.c" "$ROOT/app/src/fault_diag.c" \
    "$ROOT/app/src/sweep_math.c" -lm -o "$BUILD/test_fault_diag"
"$BUILD/test_fault_diag"

echo "all host tests passed"
