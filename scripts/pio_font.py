#!/usr/bin/env python3
"""PlatformIO pre-build hook: regenerate the TFT font pack when inputs change.

The generated files are committed, so a machine without fontTools /
freetype-py still builds with the checked-in pack.  On a developer machine the hook
subsets HarmonyOS Sans SC and JetBrains Maple Mono to the characters in
assets/fonts/ui_chars.txt and rewrites:
    app/inc/ui_font_pack.h
    app/src/ui_font_pack.c
"""

import pathlib
import shutil
import subprocess
import sys

Import("env")  # noqa: F821 - injected by PlatformIO


def main() -> None:
    root = pathlib.Path(env.subst("$PROJECT_DIR"))  # noqa: F821
    script = root / "scripts" / "gen_font.py"
    inputs = [
        root / "assets" / "fonts" / "HarmonyOS_Sans_SC_Medium_ui.ttf",
        root / "assets" / "fonts" / "JetBrainsMapleMono-Regular-latin.woff2",
        root / "assets" / "fonts" / "ui_chars.txt",
    ]
    outputs = [
        root / "app" / "inc" / "ui_font_pack.h",
        root / "app" / "src" / "ui_font_pack.c",
    ]

    if not script.exists():
        return
    if all(path.exists() for path in outputs):
        newest_input = max(path.stat().st_mtime for path in inputs if path.exists())
        oldest_output = min(path.stat().st_mtime for path in outputs)
        if oldest_output >= newest_input:
            return

    python = shutil.which("python3") or shutil.which("python") or sys.executable
    try:
        result = subprocess.run(
            [python, str(script)], cwd=root, check=False,
            text=True, capture_output=True,
        )
    except Exception as exc:  # pragma: no cover - tooling
        print(f"pio_font: cannot run gen_font.py: {exc}")
        return

    if result.returncode != 0:
        # Missing fontTools/freetype-py is the common case on a fresh Windows box;
        # keep the checked-in pack and let the build continue.
        print("pio_font: font generation skipped (using committed pack)")
        if result.stderr:
            print(result.stderr.strip())
        return
    print(result.stdout.strip())

    # SCons scanned sources before this pre-script; drop the objects that
    # depend on the generated pack so this build actually uses the new glyphs.
    build = pathlib.Path(env.subst("$BUILD_DIR"))  # noqa: F821
    for relative in (
        "src/app/src/ui_font_pack.o",
        "src/app/src/ui_text.o",
        "src/app/src/lcd_core.o",
        "src/Core/Src/ui.o",
    ):
        stale = build / relative
        if stale.exists():
            stale.unlink()


main()
