"""Print the ngspice three-board resistor diagnosis matrix as Markdown."""
import math
import re
import subprocess
import tempfile
from pathlib import Path

MODEL = Path(__file__).resolve().parents[1] / "docs/simulation/system_3board.cir"


def simulate(directory, circuit, fe, be):
    """Recompute the bias point after switching the DC-coupled 1k load."""
    deck = circuit.replace("FE_CTRL=0 BE_CTRL=0", f"FE_CTRL={fe} BE_CTRL={be}")
    deck += """.control
op
wrdata bias v(dk) v(dc) v(de)
ac lin 1 1000 1000
wrdata tone vm(n14) vm(np7)
quit
.endc
.end
"""
    (directory / "dut.cir").write_text(deck)
    for name in ("bias", "tone"):
        (directory / name).unlink(missing_ok=True)
    run = subprocess.run(["ngspice", "-n", "-b", "dut.cir"], cwd=directory,
                         capture_output=True, text=True)
    if run.returncode or not (directory / "tone").exists():
        raise RuntimeError(run.stdout + run.stderr)

    def read(name):
        return list(map(float, (directory / name).read_text().split()))[1::2]

    ch1, ch2 = read("tone")
    return 2 * ch1, 2 * ch2, read("bias")


def measure(directory, circuit):
    ch1, ch2, bias = simulate(directory, circuit, 3.3, 0)
    loaded1, _, _ = simulate(directory, circuit, 0, 0)
    _, loaded2, _ = simulate(directory, circuit, 3.3, 3.3)
    rin = 10000 * loaded1 / (ch1 - loaded1) if ch1 > loaded1 > 0 else None
    rout = 1000 * (ch2 / loaded2 - 1) if ch2 > loaded2 > 0 else None
    gain = 20 * math.log10((ch2 / 0.25) / (ch1 / 42.67)) if ch1 > 0 and ch2 > 0 else None
    return rin, rout, gain, ch2 * 1000, bias


def main():
    circuit = MODEL.read_text().split(".control\n")[0]
    cases = [("正常", circuit)]
    for i in range(1, 5):
        for name, pos in [("开路", 0), ("短路", 1)]:
            cases.append((f"R{i} {name}", circuit.replace(f"H{i}_POS=2", f"H{i}_POS={pos}")))
    print("| 状态 | Rin (Ω) | Rout (Ω) | 增益 (dB) | ADC2 (mVpp) | Vb / Vc / Ve (V) |")
    print("| --- | ---: | ---: | ---: | ---: | --- |")
    with tempfile.TemporaryDirectory() as tmp:
        for name, deck in cases:
            runs = [measure(Path(tmp), re.sub(r'\bBF=200\b', f'BF={b}', deck))
                    for b in (60, 200, 300)]

            def cell(index):
                values = [row[index] for row in runs]
                if any(v is None for v in values):
                    return "无效" if all(v is None for v in values) else "部分无效"
                return f"{values[1]:.1f} [{min(values):.1f}, {max(values):.1f}]"

            adc, bias = runs[1][3:]
            dc = " / ".join(f"{v:.2f}" for v in bias)
            print(f"| {name} | {cell(0)} | {cell(1)} | {cell(2)} | {adc:.3g} | {dc} |")


if __name__ == "__main__":
    main()
