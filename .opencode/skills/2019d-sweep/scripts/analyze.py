#!/usr/bin/env python3
"""2019D 扫频/波形分析：读 capture.json 或上位机会话 JSON，生成
session.json、sweep.csv、waveform.csv、report.md 和两张 SVG。

不依赖 numpy/matplotlib；只用标准库，方便在 WSL/Windows 的 Python 3 上跑。
"""

from __future__ import annotations

import argparse
import csv
import json
import math
import statistics
from dataclasses import dataclass
from datetime import datetime, timezone
from pathlib import Path
from typing import Any, Iterable

VREF = 3.0
FULL_SCALE = 4096.0
FRONTEND_SCALE = 1.0
SAMPLES_PER_PERIOD = 400
SAMPLE_RATE_HZ = 400_000.0
EXPECTED_RIN_OHM = 2060.0
EXPECTED_ROUT_OHM = 2820.0


@dataclass
class Point:
    freq_hz: float
    input_vpp_mv: float
    output_vpp_mv: float
    gain_db: float
    phase_deg: float


def load_json(path: Path) -> dict[str, Any]:
    with path.open('r', encoding='utf-8-sig') as fh:
        data = json.load(fh)
    if not isinstance(data, dict):
        raise ValueError(f'{path} 顶层不是 JSON 对象')
    return data


def as_list(value: Any) -> list[Any]:
    if value is None:
        return []
    return value if isinstance(value, list) else [value]


def num(value: Any, default: float = 0.0) -> float:
    try:
        result = float(value)
    except (TypeError, ValueError):
        return default
    return result if math.isfinite(result) else default


def parse_points(raw: Iterable[Any]) -> list[Point]:
    points: list[Point] = []
    for item in raw:
        if not isinstance(item, dict):
            continue
        freq = num(item.get('freqHz', item.get('freq_hz')))
        if freq <= 0:
            continue
        points.append(
            Point(
                freq_hz=freq,
                input_vpp_mv=num(item.get('inputVppMv', item.get('input_vpp_mv'))),
                output_vpp_mv=num(item.get('outputVppMv', item.get('output_vpp_mv'))),
                gain_db=num(item.get('gainDb', item.get('gain_db')), float('nan')),
                phase_deg=num(item.get('phaseDeg', item.get('phase_deg'))),
            )
        )
    return points


def parse_samples(raw: Iterable[Any]) -> list[tuple[int, int]]:
    samples: list[tuple[int, int]] = []
    for item in raw:
        if not isinstance(item, dict):
            continue
        ch1 = int(num(item.get('ch1')))
        ch2 = int(num(item.get('ch2')))
        samples.append((ch1, ch2))
    return samples


def parse_capture(data: dict[str, Any]) -> dict[str, Any]:
    statuses = [s for s in as_list(data.get('statuses')) if isinstance(s, dict)]
    last = data.get('lastStatus') if isinstance(data.get('lastStatus'), dict) else {}
    if statuses:
        last = statuses[-1]
    return {
        'source': 'capture',
        'captured_at': str(data.get('capturedAt', '')),
        'port': str(data.get('port', '')),
        'firmware': str(data.get('firmwareVersion', data.get('firmware', 'unknown'))),
        'fmin': int(num(data.get('fmin'), 1000)),
        'fmax': int(num(data.get('fmax'), 100000)),
        'points_config': int(num(data.get('points'), 61)),
        'settle_ms': int(num(data.get('settleMs'), 10)),
        'status': last,
        'capture_error': str(data.get('error') or ''),
        'points': parse_points(as_list(data.get('sweep'))),
        'samples': parse_samples(as_list(data.get('waveformData'))),
        'fault': data.get('fault'),
        'source_path': '',
    }


def parse_session(data: dict[str, Any], path: Path) -> dict[str, Any]:
    config = data.get('config') if isinstance(data.get('config'), dict) else {}
    sweep = data.get('sweep') if isinstance(data.get('sweep'), dict) else {}
    waveform = data.get('waveform') if isinstance(data.get('waveform'), dict) else {}
    resistance = data.get('resistance') if isinstance(data.get('resistance'), dict) else {}
    status = {
        'state': data.get('deviceState', 'UNKNOWN'),
        'err': 'UNKNOWN' if data.get('deviceState') == 'ERROR' else 'NONE',
        'rin_ohm': resistance.get('rinOhm', 0),
        'rout_ohm': resistance.get('routOhm', 0),
    }
    sweep_cfg = config.get('sweep') if isinstance(config.get('sweep'), dict) else {}
    return {
        'source': 'session',
        'captured_at': str(data.get('exportedAt', '')),
        'port': '',
        'firmware': str(data.get('firmwareVersion', 'unknown')),
        'fmin': int(num(sweep_cfg.get('fMinHz'), 100)),
        'fmax': int(num(sweep_cfg.get('fMaxHz'), 100000)),
        'points_config': int(num(sweep_cfg.get('points'), 61)),
        'settle_ms': int(num(sweep_cfg.get('settleMs'), 10)),
        'status': status,
        'capture_error': '',
        'points': parse_points(as_list(sweep.get('points'))),
        'samples': parse_samples(as_list(waveform.get('samples'))),
        'fault': None,
        'source_path': str(path),
    }


def gain_mid(points: list[Point]) -> float:
    gains = [p.gain_db for p in points if math.isfinite(p.gain_db)]
    return max(gains) if gains else float('nan')


def cutoff_hz(points: list[Point], mid_gain: float) -> float:
    if not math.isfinite(mid_gain) or len(points) < 2:
        return 0.0
    ordered = sorted(points, key=lambda p: p.freq_hz)
    threshold = mid_gain - 3.0
    previous: Point | None = None
    for point in ordered:
        if not math.isfinite(point.gain_db):
            continue
        if point.gain_db <= threshold:
            if previous is None or previous.freq_hz <= 0:
                return point.freq_hz
            g0 = previous.gain_db
            g1 = point.gain_db
            if g0 == g1:
                return point.freq_hz
            ratio = (threshold - g0) / (g1 - g0)
            log_f = math.log10(previous.freq_hz) + ratio * (
                math.log10(point.freq_hz) - math.log10(previous.freq_hz)
            )
            return 10 ** log_f
        previous = point
    return 0.0


def to_volts(code: float) -> float:
    return code / FULL_SCALE * VREF * FRONTEND_SCALE


def waveform_analysis(samples: list[tuple[int, int]]) -> dict[str, float]:
    if not samples:
        return {}
    ch1 = [to_volts(s[0]) for s in samples]
    ch2 = [to_volts(s[1]) for s in samples]
    dc1 = statistics.fmean(ch1)
    dc2 = statistics.fmean(ch2)
    vpp1 = max(ch1) - min(ch1)
    vpp2 = max(ch2) - min(ch2)
    phase = 0.0
    if len(samples) >= SAMPLES_PER_PERIOD + SAMPLES_PER_PERIOD // 4:
        shift = SAMPLES_PER_PERIOD // 4
        length = SAMPLES_PER_PERIOD
        i = 0.0
        q = 0.0
        for index in range(length):
            x1 = ch1[index] - dc1
            i += x1 * (ch2[index] - dc2)
            q += x1 * (ch2[index + shift] - dc2)
        phase = abs(math.degrees(math.atan2(q, i)))
    return {
        'ch1Vpp': vpp1,
        'ch2Vpp': vpp2,
        'ch1Dc': dc1,
        'ch2Dc': dc2,
        'phaseDeg': phase,
        'nonzeroSamples': sum(1 for s in samples if s[0] != 0 or s[1] != 0),
    }


def four_point_groups(points: list[Point]) -> list[dict[str, float]]:
    groups: list[dict[str, float]] = []
    for residue in range(4):
        subset = [p for i, p in enumerate(points) if i % 4 == residue]
        if not subset:
            continue
        groups.append(
            {
                'residue': residue,
                'count': len(subset),
                'input_mean': statistics.fmean(p.input_vpp_mv for p in subset),
                'output_mean': statistics.fmean(p.output_vpp_mv for p in subset),
                'gain_mean': statistics.fmean(p.gain_db for p in subset),
            }
        )
    return groups


def svg_escape(text: str) -> str:
    return (
        text.replace('&', '&amp;')
        .replace('<', '&lt;')
        .replace('>', '&gt;')
        .replace('"', '&quot;')
    )


def write_bode_svg(points: list[Point], path: Path) -> None:
    if not points:
        return
    width, height = 960, 520
    left, right, top, bottom = 80, 30, 30, 60
    plot_w = width - left - right
    plot_h = height - top - bottom
    freqs = [p.freq_hz for p in points if p.freq_hz > 0]
    gains = [p.gain_db for p in points if math.isfinite(p.gain_db)]
    if not freqs or not gains:
        return
    xmin, xmax = math.log10(min(freqs)), math.log10(max(freqs))
    if xmin == xmax:
        xmax = xmin + 1
    gmin, gmax = min(gains), max(gains)
    if gmin == gmax:
        gmin -= 1
        gmax += 1
    padding = (gmax - gmin) * 0.08
    gmin -= padding
    gmax += padding

    def x_of(freq: float) -> float:
        return left + (math.log10(freq) - xmin) / (xmax - xmin) * plot_w

    def y_of(gain: float) -> float:
        return top + (gmax - gain) / (gmax - gmin) * plot_h

    parts = [
        f'<svg xmlns="http://www.w3.org/2000/svg" width="{width}" height="{height}" viewBox="0 0 {width} {height}">',
        '<rect width="100%" height="100%" fill="#0b1220"/>',
        f'<rect x="{left}" y="{top}" width="{plot_w}" height="{plot_h}" fill="#101a2e" stroke="#334155"/>',
    ]
    for decade in range(math.ceil(xmin), math.floor(xmax) + 1):
        x = left + (decade - xmin) / (xmax - xmin) * plot_w
        parts.append(f'<line x1="{x:.1f}" y1="{top}" x2="{x:.1f}" y2="{top+plot_h}" stroke="#1e293b"/>')
        parts.append(
            f'<text x="{x:.1f}" y="{height-28}" fill="#94a3b8" font-size="13" text-anchor="middle">{10**decade:g} Hz</text>'
        )
    for step in range(6):
        gain = gmin + (gmax - gmin) * step / 5
        y = y_of(gain)
        parts.append(f'<line x1="{left}" y1="{y:.1f}" x2="{left+plot_w}" y2="{y:.1f}" stroke="#1e293b"/>')
        parts.append(
            f'<text x="{left-8}" y="{y+4:.1f}" fill="#94a3b8" font-size="13" text-anchor="end">{gain:.0f} dB</text>'
        )
    ordered = sorted((p for p in points if p.freq_hz > 0 and math.isfinite(p.gain_db)), key=lambda p: p.freq_hz)
    polyline = ' '.join(f'{x_of(p.freq_hz):.1f},{y_of(p.gain_db):.1f}' for p in ordered)
    parts.append(f'<polyline points="{polyline}" fill="none" stroke="#38bdf8" stroke-width="2"/>')
    for p in ordered:
        parts.append(f'<circle cx="{x_of(p.freq_hz):.1f}" cy="{y_of(p.gain_db):.1f}" r="2.2" fill="#7dd3fc"/>')
    parts.append(f'<text x="{left}" y="20" fill="#e2e8f0" font-size="17">2019D Bode · gain vs frequency</text>')
    parts.append('</svg>')
    path.write_text('\n'.join(parts), encoding='utf-8')


def write_waveform_svg(samples: list[tuple[int, int]], path: Path) -> None:
    if not samples:
        return
    ch1 = [to_volts(s[0]) * 1000 for s in samples]
    ch2 = [to_volts(s[1]) * 1000 for s in samples]
    width, height = 960, 420
    left, right, top, bottom = 70, 30, 30, 50
    plot_w = width - left - right
    plot_h = height - top - bottom
    values = ch1 + ch2
    vmin, vmax = min(values), max(values)
    if vmin == vmax:
        vmin -= 1
        vmax += 1
    padding = (vmax - vmin) * 0.08
    vmin -= padding
    vmax += padding

    def x_of(index: int) -> float:
        return left + index / max(1, len(samples) - 1) * plot_w

    def y_of(value: float) -> float:
        return top + (vmax - value) / (vmax - vmin) * plot_h

    parts = [
        f'<svg xmlns="http://www.w3.org/2000/svg" width="{width}" height="{height}" viewBox="0 0 {width} {height}">',
        '<rect width="100%" height="100%" fill="#0b1220"/>',
        f'<rect x="{left}" y="{top}" width="{plot_w}" height="{plot_h}" fill="#101a2e" stroke="#334155"/>',
    ]
    for step in range(5):
        value = vmin + (vmax - vmin) * step / 4
        y = y_of(value)
        parts.append(f'<line x1="{left}" y1="{y:.1f}" x2="{left+plot_w}" y2="{y:.1f}" stroke="#1e293b"/>')
        parts.append(
            f'<text x="{left-8}" y="{y+4:.1f}" fill="#94a3b8" font-size="13" text-anchor="end">{value:.0f} mV</text>'
        )
    for index in range(0, len(samples), 100):
        x = x_of(index)
        parts.append(f'<line x1="{x:.1f}" y1="{top}" x2="{x:.1f}" y2="{top+plot_h}" stroke="#1e293b"/>')
        parts.append(
            f'<text x="{x:.1f}" y="{height-18}" fill="#94a3b8" font-size="13" text-anchor="middle">{index * 2.5:.0f} µs</text>'
        )
    for series, color, label in ((ch1, '#fbbf24', 'CH1'), (ch2, '#38bdf8', 'CH2')):
        polyline = ' '.join(f'{x_of(i):.1f},{y_of(v):.1f}' for i, v in enumerate(series))
        parts.append(f'<polyline points="{polyline}" fill="none" stroke="{color}" stroke-width="1.4"/>')
        parts.append(f'<text x="{left + 10}" y="{top + 20 + (0 if label == "CH1" else 18)}" fill="{color}" font-size="14">{label}</text>')
    parts.append(f'<text x="{left}" y="20" fill="#e2e8f0" font-size="17">2019D waveform · {len(samples)} × 2.5 µs</text>')
    parts.append('</svg>')
    path.write_text('\n'.join(parts), encoding='utf-8')


def write_report(ctx: dict[str, Any], out: Path) -> None:
    points: list[Point] = ctx['points']
    groups = four_point_groups(points)
    mid = ctx['mid_gain']
    mid_valid = ctx['mid_gain_valid']
    cutoff = ctx['cutoff']
    rin = ctx['rin']
    rout = ctx['rout']
    wa = ctx['wave_analysis']
    status = ctx['status']

    checks: list[tuple[str, bool, str]] = []

    def check(name: str, ok: bool, detail: str) -> None:
        checks.append((name, ok, detail))

    check('扫频点数量', len(points) >= 10, f'{len(points)} 点')
    low = [p for p in points if p.freq_hz < 500]
    check('低频点（<500 Hz）', not low, f'{len(low)} 个点；2 ms 窗口不足 1 周期' if low else '无')
    near_zero = [p for p in points if p.input_vpp_mv < 0.5]
    check(
        '输入幅度 >0.5 mV',
        len(near_zero) <= max(2, len(points) // 5),
        f'{len(near_zero)}/{len(points)} 点接近 0（<0.5 mV）',
    )
    group_inputs = [g['input_mean'] for g in groups if g['count'] >= 4]
    four_point_bad = False
    if len(group_inputs) >= 2:
        if min(group_inputs) <= 0.0:
            four_point_bad = True
            check(
                '无 4 点周期',
                False,
                '存在 0 mV 组，index%4 输入均值 = '
                + ', '.join(f'{value:.2f}' for value in group_inputs),
            )
        else:
            ratio = max(group_inputs) / min(group_inputs)
            four_point_bad = ratio >= 2.0
            check('无 4 点周期', not four_point_bad, f'index%4 输入均值比 {ratio:.1f}×')
    else:
        check('无 4 点周期', True, '数据不足，未判定')
    check(
        'midGain 不依赖噪声点',
        math.isfinite(mid_valid) and math.isfinite(mid) and abs(mid - mid_valid) < 1.0,
        f'全部点 {mid:.2f} dB；输入≥0.5 mV 点 {mid_valid:.2f} dB',
    )
    check(
        '截止频率在扫频范围内',
        cutoff > 0 and ctx['fmin'] < cutoff < ctx['fmax'],
        f'{cutoff:.1f} Hz（范围 {ctx["fmin"]}–{ctx["fmax"]} Hz）',
    )
    check(
        'RIN 与预期同量级',
        0.3 * EXPECTED_RIN_OHM <= rin <= 3.0 * EXPECTED_RIN_OHM,
        f'{rin:.0f} Ω（预期约 {EXPECTED_RIN_OHM:.0f} Ω）',
    )
    check(
        'ROUT 与预期同量级',
        0.3 * EXPECTED_ROUT_OHM <= rout <= 3.0 * EXPECTED_ROUT_OHM,
        f'{rout:.0f} Ω（预期约 {EXPECTED_ROUT_OHM:.0f} Ω）',
    )
    if wa:
        nonzero = int(wa.get('nonzeroSamples', 0))
        check(
            '波形不是“先衰减后全 0”',
            nonzero >= 20,
            f'非零点 {nonzero}/{ctx["sample_count"]}；若只有前几个点非零，多为 C 未打开 DDS',
        )
        check(
            '波形 Vpp >1 mV',
            wa.get('ch1Vpp', 0) > 0.001,
            f'CH1 {wa.get("ch1Vpp", 0) * 1000:.2f} mVpp / CH2 {wa.get("ch2Vpp", 0) * 1000:.2f} mVpp',
        )
    else:
        check('波形数据', False, '未采集（加 -Waveform 或提供会话 JSON）')

    lines: list[str] = []
    lines.append('# 2019D 自动扫频报告')
    lines.append('')
    lines.append(f'- 采集时间：{ctx["captured_at"] or "未知"}')
    lines.append(f'- 来源：{ctx["source"]} {ctx["source_path"]}')
    if ctx['port']:
        lines.append(f'- 串口：{ctx["port"]}')
    lines.append(f'- 固件：{ctx["firmware"]}')
    lines.append(f'- 设备状态：{status.get("state", "UNKNOWN")} / err={status.get("err", "NONE")}')
    if ctx['capture_error']:
        lines.append(f'- 采集错误：`{ctx["capture_error"]}`')
    lines.append('')
    lines.append('## 1. 配置与结果')
    lines.append('')
    lines.append('| 项 | 值 |')
    lines.append('|---|---:|')
    lines.append(f'| 扫频范围 | {ctx["fmin"]}–{ctx["fmax"]} Hz |')
    lines.append(f'| 点数 | {len(points)} / 配置 {ctx["points_config"]} |')
    lines.append(f'| 稳定等待 | {ctx["settle_ms"]} ms |')
    lines.append(f'| midGain（全部点） | {mid:.2f} dB |')
    lines.append(f'| midGain（输入≥0.5 mV） | {mid_valid:.2f} dB |')
    lines.append(f'| −3 dB 截止 | {cutoff:.1f} Hz |')
    lines.append(f'| RIN / ROUT | {rin:.0f} Ω / {rout:.0f} Ω |')
    if wa:
        lines.append(
            f'| 波形 CH1/CH2 Vpp | {wa.get("ch1Vpp", 0) * 1000:.2f} mVpp / {wa.get("ch2Vpp", 0) * 1000:.2f} mVpp |'
        )
        lines.append(
            f'| 波形 DC / 相位 | {wa.get("ch1Dc", 0) * 1000:.2f} mV / {wa.get("phaseDeg", 0):.1f}° |'
        )
    lines.append('')
    lines.append('## 2. 有效性检查')
    lines.append('')
    lines.append('| 检查 | 结果 | 证据 |')
    lines.append('|---|---|---|')
    for name, ok, detail in checks:
        lines.append(f'| {name} | {"✅" if ok else "❌"} | {detail} |')
    lines.append('')
    lines.append('## 3. 4 点周期分组')
    lines.append('')
    lines.append('| index % 4 | 点数 | 输入均值 mV | 输出均值 mV | 增益均值 dB |')
    lines.append('|---:|---:|---:|---:|---:|')
    for group in groups:
        lines.append(
            f'| {group["residue"]} | {group["count"]} | {group["input_mean"]:.2f} | {group["output_mean"]:.1f} | {group["gain_mean"]:.2f} |'
        )
    lines.append('')
    lines.append('## 4. 最后 8 个点')
    lines.append('')
    lines.append('| # | 频率 Hz | 输入 mV | 输出 mV | 增益 dB | 相位 ° |')
    lines.append('|---:|---:|---:|---:|---:|---:|')
    for index, point in list(enumerate(points))[-8:]:
        lines.append(
            f'| {index} | {point.freq_hz:.0f} | {point.input_vpp_mv:.0f} | {point.output_vpp_mv:.0f} | {point.gain_db:.2f} | {point.phase_deg:.1f} |'
        )
    lines.append('')
    lines.append('## 5. 结论')
    lines.append('')
    failures = [name for name, ok, _ in checks if not ok]
    if not failures:
        lines.append('- 本次数据通过全部自动检查；可继续做 L5 对照和标定。')
    else:
        lines.append(f'- **未通过检查：{", ".join(failures)}。** 本次数据不能直接用于 DUT 频响/故障判断。')
    if low:
        lines.append('- 扫频下限低于 500 Hz；2 ms 采集窗口不足一个周期，Vpp 会随相位变化。建议 `Fmin=1000`。')
    if len(near_zero) > max(2, len(points) // 5):
        lines.append('- 大量频点输入 <0.5 mV，已到 ADC/前端噪声地板；对应增益是“输出地板 ÷ 噪声输入”，会虚高。')
    if four_point_bad:
        lines.append('- 输入幅度存在 4 点周期，优先查 DDS 频率/幅度写入（FTW、IO_UPDATE、CSR/ACR）和 80 MHz 混叠。')
    if wa and int(wa.get('nonzeroSamples', 0)) < 20:
        lines.append('- 800 点波形只有开头几个非零点，说明 `C` 采集时 DDS 已关（当前固件 `C` 不打开 DDS），不能当正弦。')
    lines.append('- 若 RIN/ROUT 与预期差一个数量级以上，先修 DDS 和 FE/BE 切换，再测电阻。')
    lines.append('')
    lines.append('## 6. 文件')
    lines.append('')
    lines.append('- `session.json`：与上位机导出的会话 JSON 同结构，可直接导入/回放。')
    lines.append('- `sweep.csv` / `waveform.csv`：原始数据。')
    lines.append('- `bode.svg` / `waveform.svg`：曲线图。')
    lines.append('- `raw.log`：串口原始应答（由 sweep.ps1 生成）。')
    lines.append('')
    (out / 'report.md').write_text('\n'.join(lines), encoding='utf-8')


def main() -> int:
    parser = argparse.ArgumentParser(description='2019D 扫频/波形分析')
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument('--capture', type=Path, help='sweep.ps1 生成的 capture.json')
    source.add_argument('--session', type=Path, help='上位机导出的 session JSON')
    parser.add_argument('--out', type=Path, required=True, help='输出目录')
    args = parser.parse_args()

    args.out.mkdir(parents=True, exist_ok=True)
    if args.capture:
        ctx = parse_capture(load_json(args.capture))
    else:
        ctx = parse_session(load_json(args.session), args.session)

    points: list[Point] = ctx['points']
    mid = gain_mid(points)
    valid_points = [p for p in points if p.input_vpp_mv >= 0.5 and math.isfinite(p.gain_db)]
    mid_valid = gain_mid(valid_points)
    cutoff = cutoff_hz(points, mid)
    status = ctx['status'] if isinstance(ctx.get('status'), dict) else {}
    rin = num(status.get('rin_ohm'), 0.0)
    rout = num(status.get('rout_ohm'), 0.0)
    wa = waveform_analysis(ctx['samples'])

    ctx.update(
        {
            'mid_gain': mid,
            'mid_gain_valid': mid_valid,
            'cutoff': cutoff,
            'rin': rin,
            'rout': rout,
            'wave_analysis': wa,
            'sample_count': len(ctx['samples']),
        }
    )

    # sweep.csv
    with (args.out / 'sweep.csv').open('w', newline='', encoding='utf-8') as fh:
        writer = csv.writer(fh)
        writer.writerow(['freq_hz', 'input_vpp_mv', 'output_vpp_mv', 'gain_db', 'phase_deg'])
        for p in points:
            writer.writerow([f'{p.freq_hz:.0f}', f'{p.input_vpp_mv:.0f}', f'{p.output_vpp_mv:.0f}', f'{p.gain_db:.2f}', f'{p.phase_deg:.1f}'])

    # waveform.csv
    if ctx['samples']:
        with (args.out / 'waveform.csv').open('w', newline='', encoding='utf-8') as fh:
            writer = csv.writer(fh)
            writer.writerow(['index', 'time_ms', 'ch1_code', 'ch2_code', 'ch1_mv', 'ch2_mv'])
            for index, (ch1, ch2) in enumerate(ctx['samples']):
                writer.writerow(
                    [
                        index,
                        f'{index * 2.5 / 1000:.4f}',
                        ch1,
                        ch2,
                        f'{to_volts(ch1) * 1000:.3f}',
                        f'{to_volts(ch2) * 1000:.3f}',
                    ]
                )

    # session.json（与上位机导出的结构一致）
    analysis = None
    if wa:
        analysis = {
            'ch1Vpp': wa['ch1Vpp'],
            'ch2Vpp': wa['ch2Vpp'],
            'ch1Dc': wa['ch1Dc'],
            'ch2Dc': wa['ch2Dc'],
            'phaseDeg': wa['phaseDeg'],
        }
    session = {
        'exportedAt': datetime.now(timezone.utc).isoformat(),
        'demo': False,
        'protocol': '2019D USB CDC',
        'config': {
            'vref': VREF,
            'frontendScale': FRONTEND_SCALE,
            'fullScale': int(FULL_SCALE),
            'samplesPerPeriod': SAMPLES_PER_PERIOD,
            'samplesPerFrame': len(ctx['samples']) or 800,
            'sweep': {
                'fMinHz': ctx['fmin'],
                'fMaxHz': ctx['fmax'],
                'points': ctx['points_config'],
                'settleMs': ctx['settle_ms'],
            },
            'doubleClickMs': 450,
        },
        'firmwareVersion': ctx['firmware'],
        'deviceState': status.get('state', 'UNKNOWN'),
        'resistance': {'rinOhm': int(rin), 'routOhm': int(rout)},
        'counters': {
            'sampleLines': len(ctx['samples']),
            'waveformFrames': 1 if ctx['samples'] else 0,
            'sweepPoints': len(points),
        },
        'waveform': {
            'seq': 1,
            'receivedAt': int(datetime.now(timezone.utc).timestamp() * 1000),
            'samples': [{'ch1': c1, 'ch2': c2} for c1, c2 in ctx['samples']],
            'analysis': analysis,
        }
        if ctx['samples']
        else None,
        'sweep': {
            'points': [
                {
                    'freqHz': int(p.freq_hz),
                    'inputVppMv': int(round(p.input_vpp_mv)),
                    'outputVppMv': int(round(p.output_vpp_mv)),
                    'gainDb': round(p.gain_db, 2),
                    'phaseDeg': round(p.phase_deg, 1),
                }
                for p in points
            ],
            'midGainDb': round(mid, 2) if math.isfinite(mid) else 0,
            'cutoffHz': round(cutoff, 3),
            'complete': len(points) == ctx['points_config'],
        },
    }
    (args.out / 'session.json').write_text(json.dumps(session, ensure_ascii=False, indent=2), encoding='utf-8')

    write_bode_svg(points, args.out / 'bode.svg')
    write_waveform_svg(ctx['samples'], args.out / 'waveform.svg')
    write_report(ctx, args.out)

    print(f'OUT={args.out}')
    print(f'POINTS={len(points)} MID={mid:.2f} dB MID_VALID={mid_valid:.2f} dB CUTOFF={cutoff:.1f} Hz')
    print(f'RIN={rin:.0f} ROUT={rout:.0f}')
    if wa:
        print(
            f'WAVE ch1={wa["ch1Vpp"] * 1000:.2f} mVpp ch2={wa["ch2Vpp"] * 1000:.2f} mVpp '
            f'nonzero={wa["nonzeroSamples"]}/{len(ctx["samples"])}'
        )
    print(f'REPORT={args.out / "report.md"}')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
