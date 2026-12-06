#!/usr/bin/env bash
# 用 Windows 原生 ST-Link 烧录 WSL 里构建的固件。
#
# 适用场景：VS Code 用 Remote - WSL，PlatformIO 的 openocd 跑在 WSL 里，
# 但 WSL2 没有 USB 直通，pio run -t upload 会报 "Error: open failed"。
# 本脚本让 WSL 通过 interop 调用 Windows 侧的 openocd.exe：构建产物仍在
# WSL，USB 访问由 Windows 完成，不需要 usbipd-win。
#
# 前提：
#   - Windows 侧安装过 PlatformIO（提供 tool-openocd）。
#   - WSL interop 可用（能执行 /mnt/c/Windows/System32/cmd.exe）。
#   - ST-Link 已插在 Windows 上，且没有被 STM32CubeProgrammer 占用。
#
# 用法（推荐从仓库根目录）：
#   pnpm flash          # WSL 里 pio run，然后调用本脚本
#   pnpm flash:only     # 只烧已经构建好的 .pio/build/.../firmware.elf
#   WIN_OPENOCD=/mnt/c/.../openocd.exe pnpm flash:only
#
# 也可以手动：
#   pio run
#   ./scripts/flash-windows.sh

set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ELF="$ROOT/.pio/build/genericSTM32G474VE/firmware.elf"

die() {
    echo "错误：$*" >&2
    exit 1
}

[[ -f "$ELF" ]] || die "找不到 $ELF，请先在 WSL 里运行 pio run"

WIN_CMD="/mnt/c/Windows/System32/cmd.exe"
[[ -x "$WIN_CMD" ]] || die "找不到 $WIN_CMD，WSL interop 可能未启用"

# 取 Windows 的 %USERPROFILE% / %TEMP%，转成 WSL 路径。
win_path() {
    "$WIN_CMD" /c "echo $1" | tr -d '\r'
}

PROFILE_WSL="$(wslpath -u "$(win_path '%USERPROFILE%')")"
TEMP_WSL="$(wslpath -u "$(win_path '%TEMP%')")"

OPENOCD="${WIN_OPENOCD:-$PROFILE_WSL/.platformio/packages/tool-openocd/bin/openocd.exe}"
[[ -x "$OPENOCD" ]] || die "找不到 Windows openocd.exe：$OPENOCD
可用 WIN_OPENOCD=/mnt/c/.../openocd.exe 指定，或先在 Windows 侧安装 PlatformIO"

SCRIPTS_WSL="$(cd "$(dirname "$OPENOCD")/../openocd/scripts" && pwd)"
[[ -f "$SCRIPTS_WSL/interface/stlink.cfg" ]] || die "找不到 OpenOCD scripts：$SCRIPTS_WSL"

# OpenOCD 是 Windows 程序，给它 Windows 路径；反斜杠换成正斜杠更稳。
to_win() {
    wslpath -w "$1" | tr -d '\r' | sed 's#\\#/#g'
}

# 固件先复制到 Windows %TEMP%，避免 UNC 路径和 WSL 根目录权限问题。
WIN_ELF="$TEMP_WSL/xpulse-firmware.elf"
cp "$ELF" "$WIN_ELF"
WIN_ELF_PATH="$(to_win "$WIN_ELF")"
WIN_SCRIPTS_PATH="$(to_win "$SCRIPTS_WSL")"

echo "Windows OpenOCD: $OPENOCD"
echo "固件:            $WIN_ELF_PATH"
echo

"$OPENOCD" \
    -s "$WIN_SCRIPTS_PATH" \
    -f interface/stlink.cfg \
    -c "transport select swd" \
    -f target/stm32g4x.cfg \
    -c "program {$WIN_ELF_PATH} verify reset; shutdown;"
