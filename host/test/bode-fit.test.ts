import assert from 'node:assert/strict';
import test from 'node:test';

import { fitBodeCurve } from '../src/core/index.ts';

type Point = { freqHz: number; gainDb: number };

function lowPassGain(freqHz: number, cutoffHz: number): number {
  const ratio = freqHz / cutoffHz;
  return -10 * Math.log10(1 + ratio * ratio);
}

function makeLowPass(count = 61): Point[] {
  const points: Point[] = [];
  for (let index = 0; index < count; index += 1) {
    const ratio = index / (count - 1);
    const freqHz = 100 * 1000 ** ratio;
    const noise = 2.2 * Math.sin(index * 1.7) + 0.9 * Math.cos(index * 3.1);
    points.push({ freqHz, gainDb: lowPassGain(freqHz, 10000) + noise });
  }
  return points;
}

function rms(values: number[]): number {
  return Math.sqrt(values.reduce((sum, value) => sum + value * value, 0) / values.length);
}

test('fitBodeCurve: 一阶低通去噪后的 RMS 明显下降', () => {
  const points = makeLowPass();
  const result = fitBodeCurve(points);
  assert.equal(result.fitDb.length, points.length);
  assert.ok(result.span >= 5);
  assert.ok(result.span % 2 === 1);

  const ideal = points.map((point) => lowPassGain(point.freqHz, 10000));
  const rawError = rms(points.map((point, index) => point.gainDb - ideal[index]!));
  const fitError = rms(result.fitDb.map((value, index) => value - ideal[index]!));

  assert.ok(
    fitError < rawError * 0.65,
    `fit RMS ${fitError.toFixed(3)} 应明显小于 raw RMS ${rawError.toFixed(3)}`,
  );
});

test('fitBodeCurve: 平坦响应保持平坦', () => {
  const points: Point[] = Array.from({ length: 61 }, (_value, index) => ({
    freqHz: 100 * 1000 ** (index / 60),
    gainDb: 7.25,
  }));

  const result = fitBodeCurve(points);
  for (const value of result.fitDb) {
    assert.ok(Math.abs(value - 7.25) < 0.01, `平坦响应拟合值 ${value}`);
  }
});

test('fitBodeCurve: 单个大幅毛刺被稳健权重压低', () => {
  const points = makeLowPass();
  const spikeIndex = 30;
  points[spikeIndex] = {
    freqHz: points[spikeIndex]!.freqHz,
    gainDb: points[spikeIndex]!.gainDb + 24,
  };

  const result = fitBodeCurve(points);
  const expected = lowPassGain(points[spikeIndex]!.freqHz, 10000);
  const error = Math.abs(result.fitDb[spikeIndex]! - expected);
  assert.ok(error < 5, `毛刺处拟合误差 ${error.toFixed(2)} dB 应小于 5 dB`);
});

test('fitBodeCurve: 空数据与少量点', () => {
  assert.deepEqual(fitBodeCurve([]), {
    xLog: [],
    gainDb: [],
    fitDb: [],
    span: 0,
  });

  const short = [
    { freqHz: 100, gainDb: 1 },
    { freqHz: 1000, gainDb: 0 },
    { freqHz: 10000, gainDb: -3 },
  ];
  const result = fitBodeCurve(short);
  assert.deepEqual(result.gainDb, [1, 0, -3]);
  assert.deepEqual(result.fitDb, [1, 0, -3]);
});
