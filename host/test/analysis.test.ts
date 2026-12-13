import assert from 'node:assert/strict';
import { test } from 'node:test';

import {
  DEFAULT_ANALYSIS_CONFIG,
  analyzeSweep,
  analyzeWaveform,
  toVolts,
  type Sample,
  type SweepPoint,
} from '../src/core/index.ts';

const SAMPLE_COUNT = 800;
const SAMPLES_PER_PERIOD = 400;
const VREF = 3.0;
const FULL_SCALE = 4096;

function toCode(volts: number): number {
  return Math.max(0, Math.min(4095, Math.round((volts / VREF) * FULL_SCALE)));
}

function makeFrame(
  ch1Vpp: number,
  ch1Dc: number,
  ch2Vpp: number,
  ch2Dc: number,
  ch2PhaseDeg: number,
): Sample[] {
  const phase = (ch2PhaseDeg * Math.PI) / 180;
  const samples: Sample[] = [];

  for (let index = 0; index < SAMPLE_COUNT; index += 1) {
    const theta = (2 * Math.PI * index) / SAMPLES_PER_PERIOD;
    samples.push({
      ch1: toCode(ch1Dc + (ch1Vpp / 2) * Math.sin(theta)),
      ch2: toCode(ch2Dc + (ch2Vpp / 2) * Math.sin(theta + phase)),
    });
  }
  return samples;
}

test('toVolts: 码值换算与前端系数', () => {
  assert.equal(toVolts(0, DEFAULT_ANALYSIS_CONFIG), 0);
  assert.ok(Math.abs(toVolts(4096, DEFAULT_ANALYSIS_CONFIG) - 3.0) < 1e-12);
  assert.ok(
    Math.abs(toVolts(2048, { ...DEFAULT_ANALYSIS_CONFIG, frontendScale: 10 }) - 15.0) < 1e-12,
  );
  assert.ok(Math.abs(toVolts(2048, { ...DEFAULT_ANALYSIS_CONFIG, fullScale: 2048 }) - 3.0) < 1e-12);
});

test('analyzeWaveform: 合成 1 kHz 正弦的 Vpp / DC / 相位', () => {
  // CH1: 1.0–2.5 V（Vpp 1.5，DC 1.75）；CH2: 0–2 V（Vpp 2，DC 1），滞后 60°。
  const samples = makeFrame(1.5, 1.75, 2.0, 1.0, -60);
  const result = analyzeWaveform(samples, DEFAULT_ANALYSIS_CONFIG);

  assert.equal(result.ch1Volts.length, SAMPLE_COUNT);
  assert.equal(result.ch2Volts.length, SAMPLE_COUNT);
  assert.ok(Math.abs(result.ch1Dc - 1.75) < 0.01);
  assert.ok(Math.abs(result.ch2Dc - 1.0) < 0.01);
  assert.ok(Math.abs(result.ch1Vpp - 1.5) < 0.01);
  assert.ok(Math.abs(result.ch2Vpp - 2.0) < 0.01);
  assert.ok(Math.abs(result.phaseDeg - 60) < 0.5);
  assert.ok(result.phaseDeg >= 0 && result.phaseDeg <= 180);
});

test('analyzeWaveform: 超前与 180° 都收敛到 0..180', () => {
  const leading = analyzeWaveform(makeFrame(1.5, 1.75, 2.0, 1.0, 60), DEFAULT_ANALYSIS_CONFIG);
  assert.ok(Math.abs(leading.phaseDeg - 60) < 0.5);

  const inverted = analyzeWaveform(makeFrame(1.5, 1.75, 2.0, 1.0, 180), DEFAULT_ANALYSIS_CONFIG);
  assert.ok(Math.abs(inverted.phaseDeg - 180) < 0.5);
});

test('analyzeWaveform: 空帧返回零值而不是 NaN', () => {
  const result = analyzeWaveform([], DEFAULT_ANALYSIS_CONFIG);

  assert.deepEqual(result.ch1Volts, []);
  assert.deepEqual(result.ch2Volts, []);
  assert.equal(result.ch1Vpp, 0);
  assert.equal(result.ch2Vpp, 0);
  assert.equal(result.ch1Dc, 0);
  assert.equal(result.ch2Dc, 0);
  assert.equal(result.phaseDeg, 0);
});

function sweepPoint(freqHz: number, gainDb: number): SweepPoint {
  return {
    freqHz,
    inputVppMv: 1000,
    outputVppMv: 1000,
    gainDb,
    phaseDeg: 0,
  };
}

test('analyzeSweep: -3 dB 截止频率按 log10(f) 插值', () => {
  const result = analyzeSweep([
    sweepPoint(100, 6),
    sweepPoint(1000, 6),
    sweepPoint(10000, 0),
  ]);

  assert.equal(result.midGainDb, 6);
  // 阈值 3 dB 正好落在 1000 Hz(+6) 与 10000 Hz(0) 的中点。
  assert.ok(Math.abs(result.cutoffHz - 10 ** 3.5) < 1e-9);
});

test('analyzeSweep: 频点乱序也按频率升序找交点', () => {
  const result = analyzeSweep([
    sweepPoint(10000, 0),
    sweepPoint(100, 6),
    sweepPoint(1000, 6),
  ]);

  assert.equal(result.midGainDb, 6);
  assert.ok(Math.abs(result.cutoffHz - 10 ** 3.5) < 1e-9);
});

test('analyzeSweep: 无下降交点返回 0', () => {
  assert.deepEqual(analyzeSweep([]), { midGainDb: Number.NaN, lowCutoffHz: 0, cutoffHz: 0 });
  assert.deepEqual(analyzeSweep([sweepPoint(1000, 6)]), {
    midGainDb: 6,
    lowCutoffHz: 0,
    cutoffHz: 0,
  });
  // 1 kHz 为 −1，阈值 −4；所有点都在阈值以上，没有下降交点。
  assert.deepEqual(analyzeSweep([sweepPoint(100, 0), sweepPoint(1000, -1)]), {
    midGainDb: -1,
    lowCutoffHz: 0,
    cutoffHz: 0,
  });
});

test('analyzeSweep: 忽略非法频率与增益', () => {
  const result = analyzeSweep([
    sweepPoint(0, 100),
    sweepPoint(100, 6),
    sweepPoint(1000, 6),
    { ...sweepPoint(2000, 0), gainDb: Number.NaN },
    sweepPoint(10000, 0),
  ]);

  assert.equal(result.midGainDb, 6);
  assert.ok(Math.abs(result.cutoffHz - 10 ** 3.5) < 1e-9);
});

test('1 kHz 左右分别取最近交点，忽略低频侧额外峰值', () => {
  const result = analyzeSweep([
    sweepPoint(10, 48), sweepPoint(100, 30), sweepPoint(500, 37),
    sweepPoint(1000, 40), sweepPoint(10000, 37), sweepPoint(100000, 20),
  ]);
  assert.deepEqual(result, { midGainDb: 40, lowCutoffHz: 500, cutoffHz: 10000 });
});

test('缺少 1 kHz 频点时对数插值，不外推', () => {
  const result = analyzeSweep([sweepPoint(500, 10), sweepPoint(2000, 20)]);
  assert.equal(result.midGainDb, 15);
  assert.ok(Math.abs(result.lowCutoffHz - 1000 * 0.5 ** 0.6) < 1e-6);
  assert.ok(Number.isNaN(analyzeSweep([sweepPoint(2000, 20)]).midGainDb));
});
