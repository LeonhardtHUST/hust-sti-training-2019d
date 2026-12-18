import type { WaveformAnalysis } from '../analysis/waveform.ts';
import type { SweepAnalysis } from '../analysis/sweep.ts';
import type { SweepPoint } from '../types.ts';

// 软件四单次帧与网页时域图共用的标称时基。扫频帧另有自适应采样率。
export const SAMPLE_MS = 1000 / 400000;
const left = 106;
const right = 1138;
const blue = '#1754b4';
const teal = '#007664';
const amber = '#b24b13';
type Series = { name: string; color: string; values: number[] };
type Tick = { x: number; label: string };

function label(value: number): string {
  return String(Number(value.toPrecision(5)));
}

function svg(title: string, height: number, body: string): string {
  // 所有标签由常量或数值生成，禁止把导入文件的文本拼进 XML。
  return `<svg xmlns="http://www.w3.org/2000/svg" width="1200" height="${height}" viewBox="0 0 1200 ${height}">
<title>${title}</title>
<rect width="100%" height="100%" fill="white"/>
<g font-family="system-ui, sans-serif" font-size="16" fill="#243c54" text-anchor="middle">
${body}
</g></svg>`;
}

/** 按十进制步长绘制 3–6 条主网格线，避免坐标轴充满无意义的小数。 */
function linearTicks(min: number, max: number): number[] {
  const rough = (max - min) / 6;
  const unit = 10 ** Math.floor(Math.log10(rough));
  const step = ([1, 2, 2.5, 5].find((n) => n * unit >= rough) ?? 10) * unit;
  const first = Math.ceil(min / step);
  const count = Math.floor(max / step) - first + 1;
  if (!Number.isFinite(count) || count < 1 || count > 10) return [min, max];
  return Array.from({ length: count }, (_, i) => (first + i) * step);
}

function ticks(min: number, max: number, logarithmic: boolean): Tick[] {
  if (min === max) return [{ x: min, label: label(logarithmic ? 10 ** min : min) }];
  if (!logarithmic) return linearTicks(min, max).map((x) => ({ x, label: label(x) }));
  const positions = [min];
  if (max - min >= 1.5) {
    const gap = (max - min) / 10;
    for (let x = Math.ceil(min); x < max; x++) {
      if (x - positions.at(-1)! >= gap && max - x >= gap) positions.push(x);
    }
  } else {
    for (let n = 1; n < 5; n++) positions.push(min + (max - min) * n / 5);
  }
  positions.push(max);
  return positions.map((x) => ({ x, label: label(10 ** x) }));
}

/** 以线性坐标渲染。波特图在调用前转换到 log10(f)，刻度仍显示 Hz。 */
function panel(
  top: number, bottom: number, unit: string, xValues: number[], series: Series[],
  log: boolean, band?: SweepAnalysis,
): string {
  const start = xValues[0]!;
  // 时域横轴覆盖整帧时长，最后一个采样时刻在右边界前一个采样间隔。
  const end = log ? xValues.at(-1)! : xValues.length * SAMPLE_MS;
  const x = (value: number) => start === end ? (left + right) / 2
    : left + (right - left) * (value - start) / (end - start);
  let low = Infinity, high = -Infinity;
  for (const channel of series) {
    for (const value of channel.values) {
      low = Math.min(low, value);
      high = Math.max(high, value);
    }
  }
  const threshold = band ? band.midGainDb - 3 : NaN;
  if (Number.isFinite(threshold)) low = Math.min(low, threshold);
  const padding = (high - low) * 0.08 || 1;
  low -= padding;
  high += padding;
  const y = (value: number) => bottom - (bottom - top) * (value - low) / (high - low);
  const content: string[] = [
    `<text x="${left}" y="${top - 25}" text-anchor="start" font-size="21" font-weight="600">${unit}</text>`,
    `<rect x="${left}" y="${top}" width="${right - left}" height="${bottom - top}" fill="#f7f9fc"/>`,
  ];
  for (const value of linearTicks(low, high)) {
    const py = y(value);
    content.push(`<path d="M${left} ${py}H${right}" stroke="#d5e0ec"/>
<text x="${left - 12}" y="${py + 6}" text-anchor="end">${label(value)}</text>`);
  }
  for (const tick of ticks(start, end, log)) {
    const px = x(tick.x);
    content.push(`<path d="M${px} ${top}V${bottom}" stroke="#d5e0ec"/>
<text x="${px}" y="${bottom + 25}">${tick.label}</text>`);
  }
  content.push(`<text x="620" y="${bottom + 54}">${log ? '频率 / Hz（对数）' : '时间 / ms'}</text>`);
  if (band && Number.isFinite(threshold)) {
    content.push(`<path stroke="${amber}" stroke-dasharray="8 5" d="M${left} ${y(threshold)}H${right}"/>
<text fill="${amber}" x="565" y="${top - 25}">−3 dB 阈值 · ${label(threshold)} dB</text>`);
    for (const hz of [band.lowCutoffHz, band.cutoffHz]) {
      if (hz > 0) content.push(`<circle cx="${x(Math.log10(hz))}" cy="${y(threshold)}" r="6" fill="${amber}"/>`);
    }
  }
  series.forEach(({ name, values, color }, index) => {
    const coords = values.map((value, i) =>
      `${x(xValues[i]!).toFixed(2)},${y(value).toFixed(2)}`,
    );
    content.push(`<text fill="${color}" x="${right - 180 * index}" y="${top - 25}" text-anchor="end">${name}</text>
<polyline fill="none" stroke="${color}" stroke-width="2.4" stroke-linejoin="round" points="${coords.join(' ')}"/>`);
    if (coords.length <= 128) {
      for (const point of coords) {
        content.push(`<circle transform="translate(${point})" r="3" fill="${color}"/>`);
      }
    }
  });
  return content.join('\n');
}

export function waveformSvg(frame: WaveformAnalysis, zoomStart = false): string {
  const times = frame.ch1Volts.map((_, i) => i * SAMPLE_MS);
  const series = [
    { name: 'ADC CH1', color: blue, values: frame.ch1Volts.map((v) => v * 1000) },
    { name: 'ADC CH2', color: teal, values: frame.ch2Volts.map((v) => v * 1000) },
  ];
  const full = panel(70, 432, '时域波形 · 电压 / mV', times, series, false);
  if (!zoomStart || times.length <= 32) return svg('双通道时域波形', 510, full);
  const detail = panel(562, 842, '前 32 点放大 · 电压 / mV', times.slice(0, 32),
    series.map((s) => ({ ...s, values: s.values.slice(0, 32) })), false);
  return svg('双通道时域波形', 920, full + detail);
}

export function bodeSvg(points: SweepPoint[], band: SweepAnalysis): string {
  const logs = points.map((p) => Math.log10(p.freqHz));
  return svg('幅频与相频特性', 810,
    panel(70, 360, '幅频特性 · 增益 / dB', logs, [
      { name: '上报增益', color: blue, values: points.map((p) => p.gainDb) },
    ], true, band) +
    panel(488, 734, '相频特性 · 相位 / °', logs, [
      { name: '上报相位', color: teal, values: points.map((p) => p.phaseDeg) },
    ], true));
}
