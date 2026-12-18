/**
 * 基于全局 uPlot 的两张图：时域波形与扫频 Bode。
 *
 * uPlot 由 /vendor/uplot.js 以 IIFE 形式加载，类型见 uplot.d.ts。
 * 这里不依赖打包器，也不 import npm 包。
 */

import { fitBodeCurve } from '../src/core/index.ts';
import type { SweepPoint } from '../src/core/index.ts';
import { formatFrequency } from './ui.ts';

const AXIS_COLOR = '#94a3b8';
const GRID_COLOR = 'rgba(148, 163, 184, 0.16)';
const FONT = '11px "Segoe UI", "Microsoft YaHei", system-ui, sans-serif';

const CH1_COLOR = '#38bdf8';
const CH2_COLOR = '#fb7185';
const GAIN_COLOR = '#34d399';
const FIT_COLOR = 'rgba(148, 163, 184, 0.62)';
const REFERENCE_COLOR = '#fbbf24';

const SAMPLE_INTERVAL_MS = 0.0025;

function assertUPlot(): void {
  if (typeof uPlot === 'undefined') {
    throw new Error(
      'uPlot 未加载：请确认 /vendor/uplot.js 可以访问，并刷新页面。',
    );
  }
}

function createEmptyOverlay(container: HTMLElement, text: string): HTMLDivElement {
  const overlay = document.createElement('div');
  overlay.className = 'plot-empty';
  overlay.textContent = text;
  container.append(overlay);
  return overlay;
}

function plotSize(container: HTMLElement): UPlotSize {
  return {
    width: Math.max(160, Math.floor(container.clientWidth || 640)),
    // uPlot 将图例排在绘图区下方，预留一行再计算画布高度。
    height: Math.max(160, Math.floor(container.clientHeight || 280) - 38),
  };
}

/** 时域波形：x = ms，y = mV。 */
export class WaveformPlot {
  #container: HTMLElement;
  #plot: UPlot;
  #empty: HTMLDivElement;
  #resizeObserver: ResizeObserver;

  constructor(container: HTMLElement) {
    assertUPlot();
    this.#container = container;

    const host = document.createElement('div');
    host.className = 'plot-host';
    container.append(host);
    this.#empty = createEmptyOverlay(container, '等待单次采集数据（C）');

    const size = plotSize(container);
    const options: UPlotOptions = {
      width: size.width,
      height: size.height,
      padding: [12, 14, 0, 0],
      cursor: {
        show: true,
        drag: { x: true, y: false, setScale: false },
      },
      legend: { show: true, live: false },
      scales: {
        x: {
          time: false,
          range: (_self, _min, max) => [0, max > 0 ? max : 1.995],
        },
        y: { auto: true },
      },
      axes: [
        {
          stroke: AXIS_COLOR,
          font: FONT,
          label: '时间 / ms',
          labelFont: FONT,
          size: 34,
          space: 54,
          grid: { stroke: GRID_COLOR, width: 1 },
          ticks: { stroke: AXIS_COLOR, width: 1 },
          values: (_self, splits) => splits.map((value) => value.toFixed(2)),
        },
        {
          stroke: AXIS_COLOR,
          font: FONT,
          label: '电压 / mV',
          labelFont: FONT,
          size: 58,
          grid: { stroke: GRID_COLOR, width: 1 },
          ticks: { stroke: AXIS_COLOR, width: 1 },
          values: (_self, splits) => splits.map((value) => value.toFixed(0)),
        },
      ],
      series: [
        {
          label: '时间',
          value: (_self, value) =>
            value === null ? '—' : `${value.toFixed(4)} ms`,
        },
        {
          label: 'ADC CH1',
          stroke: CH1_COLOR,
          width: 1.6,
          points: { show: false },
          value: (_self, value) =>
            value === null ? '—' : `${value.toFixed(1)} mV`,
        },
        {
          label: 'ADC CH2',
          stroke: CH2_COLOR,
          width: 1.6,
          points: { show: false },
          value: (_self, value) =>
            value === null ? '—' : `${value.toFixed(1)} mV`,
        },
      ],
    };

    this.#plot = new uPlot(options, [[], [], []], host);
    this.#resizeObserver = new ResizeObserver(() => {
      this.#resize();
    });
    this.#resizeObserver.observe(container);
  }

  setWaveform(timeMs: number[], ch1Mv: number[], ch2Mv: number[]): void {
    if (timeMs.length === 0) {
      this.clear();
      return;
    }
    this.#empty.hidden = true;
    this.#plot.setData([timeMs, ch1Mv, ch2Mv]);
  }

  clear(text = '等待单次采集数据（C）'): void {
    this.#empty.textContent = text;
    this.#empty.hidden = false;
    this.#plot.setData([[], [], []]);
  }

  destroy(): void {
    this.#resizeObserver.disconnect();
    this.#plot.destroy();
  }

  #resize(): void {
    const size = plotSize(this.#container);
    this.#plot.setSize(size);
  }
}

function bodeSplits(
  self: UPlot,
  _axisIdx: number,
  scaleMin: number,
  scaleMax: number,
): number[] {
  // 这里的 scaleMin / scaleMax 已经是 log10(f)，不要再取一次对数。
  const min = Math.min(scaleMin, scaleMax);
  const max = Math.max(scaleMin, scaleMax);
  if (!Number.isFinite(min) || !Number.isFinite(max) || max <= min) {
    return [];
  }

  const startExponent = Math.floor(min);
  const endExponent = Math.ceil(max);
  const splits: number[] = [];
  const multipliers = [1, 2, 5];

  for (let exponent = startExponent; exponent <= endExponent; exponent += 1) {
    for (const multiplier of multipliers) {
      const logFrequency = exponent + Math.log10(multiplier);
      if (logFrequency < min - 1e-9 || logFrequency > max + 1e-9) {
        continue;
      }
      if (splits.length === 0 || logFrequency > splits[splits.length - 1] + 1e-9) {
        splits.push(logFrequency);
      }
    }
  }

  // 在 CSS 像素空间筛选刻度，优先保留十倍频程，再补 2、5 倍刻度。
  const gap = (max - min) * 68 / Math.max(1, self.width - 116);
  const labels: number[] = [];
  for (const x of [...splits.filter(Number.isInteger), ...splits.filter(v => !Number.isInteger(v))]) {
    if (labels.every(other => Math.abs(other - x) >= gap)) labels.push(x);
  }
  if (!labels.length) return [min, max];
  return labels.sort((a, b) => a - b);
}

/** 扫频 Bode：x 为 log10(f)，y 为 dB；第三条 series 是 -3 dB 参考线。 */
export class BodePlot {
  #container: HTMLElement;
  #plot: UPlot;
  #empty: HTMLDivElement;
  #resizeObserver: ResizeObserver;

  constructor(container: HTMLElement) {
    assertUPlot();
    this.#container = container;

    const host = document.createElement('div');
    host.className = 'plot-host';
    container.append(host);
    this.#empty = createEmptyOverlay(container, '等待扫频数据（S）');

    const size = plotSize(container);
    const options: UPlotOptions = {
      width: size.width,
      height: size.height,
      padding: [12, 32, 0, 0],
      cursor: {
        show: true,
        drag: { x: true, y: false, setScale: false },
      },
      legend: { show: true, live: false },
      scales: {
        x: {
          time: false,
          range: (_self, min, max) => {
            if (!Number.isFinite(min) || !Number.isFinite(max)) {
              return [1.9, 5.1];
            }
            if (max - min < 0.05) {
              return [min - 0.1, max + 0.1];
            }
            return [min, max];
          },
        },
        y: { auto: true },
      },
      axes: [
        {
          stroke: AXIS_COLOR,
          font: FONT,
          label: '频率（对数轴）',
          labelFont: FONT,
          size: 36,
          grid: { stroke: GRID_COLOR, width: 1 },
          ticks: { stroke: AXIS_COLOR, width: 1 },
          splits: bodeSplits,
          values: (_self, splits) =>
            splits.map((value) => formatFrequency(10 ** value)),
        },
        {
          stroke: AXIS_COLOR,
          font: FONT,
          label: '增益 / dB',
          labelFont: FONT,
          size: 54,
          grid: { stroke: GRID_COLOR, width: 1 },
          ticks: { stroke: AXIS_COLOR, width: 1 },
          values: (_self, splits) => splits.map((value) => value.toFixed(1)),
        },
      ],
      series: [
        {
          label: '频率',
          value: (_self, value) =>
            value === null ? '—' : formatFrequency(10 ** value),
        },
        {
          label: '拟合',
          stroke: FIT_COLOR,
          width: 2.4,
          points: { show: false },
          value: (_self, value) =>
            value === null ? '—' : `${value.toFixed(2)} dB`,
        },
        {
          label: '增益',
          stroke: GAIN_COLOR,
          width: 1.8,
          points: { show: false },
          value: (_self, value) =>
            value === null ? '—' : `${value.toFixed(2)} dB`,
        },
        {
          label: '−3 dB 参考',
          stroke: REFERENCE_COLOR,
          width: 1,
          dash: [6, 4],
          points: { show: false },
          value: (_self, value) =>
            value === null ? '—' : `${value.toFixed(2)} dB`,
        },
      ],
    };

    this.#plot = new uPlot(options, [[], [], [], []], host);
    this.#resizeObserver = new ResizeObserver(() => {
      this.#resize();
    });
    this.#resizeObserver.observe(container);
  }

  setSweep(points: SweepPoint[], midGainDb: number): void {
    const ordered = points
      .filter(
        (point) =>
          Number.isFinite(point.freqHz) &&
          point.freqHz > 0 &&
          Number.isFinite(point.gainDb),
      )
      .slice()
      .sort((left, right) => left.freqHz - right.freqHz);

    if (ordered.length === 0) {
      this.clear();
      return;
    }

    const fit = fitBodeCurve(ordered);
    const x: number[] = fit.xLog;
    const gain: number[] = fit.gainDb;
    const fitted: number[] = fit.fitDb;
    const reference: Array<number | null> = [];
    const hasReference = Number.isFinite(midGainDb);
    const threshold = hasReference ? midGainDb - 3 : null;

    for (let index = 0; index < x.length; index += 1) {
      reference.push(threshold);
    }

    this.#empty.hidden = true;
    this.#plot.setData([x, fitted, gain, reference]);
  }

  clear(text = '等待扫频数据（S）'): void {
    this.#empty.textContent = text;
    this.#empty.hidden = false;
    this.#plot.setData([[], [], [], []]);
  }

  destroy(): void {
    this.#resizeObserver.disconnect();
    this.#plot.destroy();
  }

  #resize(): void {
    const size = plotSize(this.#container);
    this.#plot.setSize(size);
  }
}

/** 波形 x 轴固定按 2.5 µs/点生成（单位 ms）。 */
export function waveformTimeAxis(sampleCount: number): number[] {
  const time = new Array<number>(sampleCount);
  for (let index = 0; index < sampleCount; index += 1) {
    time[index] = index * SAMPLE_INTERVAL_MS;
  }
  return time;
}
