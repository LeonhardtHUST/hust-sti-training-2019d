#!/usr/bin/env bash
# WSL 一键构建 + 烧录：pio run -> Windows 原生 OpenOCD。
#
# 这是 package.json 的 "flash" 入口。它只负责在 WSL 里构建，然后委托
# scripts/flash-windows.sh 通过 WSL interop 调用 Windows 侧 openocd.exe；
# WSL2 本身仍然不直通 USB。
#
# 用法：
#   pnpm flash
#   PIO=/path/to/pio pnpm flash

set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

die() {
    echo "错误：$*" >&2
    exit 1
}

if [[ -n "${PIO:-}" ]]; then
    PIO_BIN="$PIO"
elif command -v pio >/dev/null 2>&1; then
    PIO_BIN="$(command -v pio)"
elif [[ -x "$HOME/.platformio/penv/bin/pio" ]]; then
    PIO_BIN="$HOME/.platformio/penv/bin/pio"
else
    die "找不到 pio；请安装 PlatformIO Core，或用 PIO=/path/to/pio 指定"
fi

echo "PlatformIO:      $PIO_BIN"
echo "构建目录:        $ROOT"
echo

"$PIO_BIN" run
exec bash "$ROOT/scripts/flash-windows.sh"
