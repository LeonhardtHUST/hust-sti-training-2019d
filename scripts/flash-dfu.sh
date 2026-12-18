#!/usr/bin/env bash
# WSL 中构建，使用 Windows STM32CubeProgrammer 通过 USB DFU 烧录。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ENV_NAME=genericSTM32G474VE
ELF="$ROOT/.pio/build/$ENV_NAME/firmware.elf"

die() {
  echo "错误：$*" >&2
  exit 1
}

case "${1:-}" in
  ''|--only) ;;
  *) die "用法：pnpm flash:dfu [--only]" ;;
esac
[[ $# -le 1 ]] || die "用法：pnpm flash:dfu [--only]"

CLI="${WIN_CUBE_PROGRAMMER:-}"
if [[ -z "$CLI" ]]; then
  for candidate in \
    "/mnt/c/Program Files/STMicroelectronics/STM32Cube/STM32CubeProgrammer/bin/STM32_Programmer_CLI.exe" \
    /mnt/c/ST/STM32CubeCLT_*/STM32CubeProgrammer/bin/STM32_Programmer_CLI.exe; do
    if [[ -x "$candidate" ]]; then
      CLI="$candidate"
      break
    fi
  done
fi
[[ -x "$CLI" ]] || die "找不到 Windows STM32CubeProgrammer CLI，请用 WIN_CUBE_PROGRAMMER 指定其 WSL 路径"

if [[ "${1:-}" != --only ]]; then
  PIO_BIN="${PIO:-$(command -v pio || true)}"
  PIO_BIN="${PIO_BIN:-$HOME/.platformio/penv/bin/pio}"
  "$PIO_BIN" run -d "$ROOT" -e "$ENV_NAME"
fi
[[ -f "$ELF" ]] || die "找不到 $ELF，请先运行 pnpm flash:dfu"

PORT="${DFU_PORT:-USB1}"
LIST="$("$CLI" -l usb | tr -d '\r')"
printf '%s\n' "$LIST"
if ! printf '%s\n' "$LIST" | awk -v port="$PORT" '
  $1 == "Device" && $2 == "Index" && $3 == ":" && $4 == port { found = 1 }
  END { exit !found }
'; then
  die "未找到 $PORT，请按住 KEY1 并按一下 KEY2，再松开 KEY1；多个设备时用 DFU_PORT 指定接口"
fi

# 让 Windows CLI 从本地临时目录读取 ELF。
WIN_CMD=/mnt/c/Windows/System32/cmd.exe
TEMP_WIN="$(cd "$(dirname "$WIN_CMD")" && "$WIN_CMD" /c 'echo %TEMP%' | tr -d '\r')"
TEMP_DIR="$(wslpath -u "$TEMP_WIN")"
STAGED_DIR="$(mktemp -d "$TEMP_DIR/xpulse-dfu.XXXXXXXX")"
trap 'rm -f "$STAGED_DIR/firmware.elf"; rmdir "$STAGED_DIR"' EXIT
cp "$ELF" "$STAGED_DIR/firmware.elf"
"$CLI" -c "port=$PORT" -d "$(wslpath -w "$STAGED_DIR/firmware.elf")" -v
echo "烧录并校验完成。松开 KEY1 后按 KEY2，从 Flash 启动。"
