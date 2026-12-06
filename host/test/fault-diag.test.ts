import assert from 'node:assert/strict';
import { test } from 'node:test';

import {
  FAULT_FLAG_C1_DOUBLE_UNOBSERVABLE,
  classifyFault,
  diagnoseFault,
  extractFaultFeatures,
  faultAdviceZh,
  faultLabelZh,
} from '../src/core/index.ts';
import type { FaultFeatures } from '../src/core/index.ts';

function features(
  rinOhm: number,
  routOhm: number,
  gainMidDb: number,
  lowShapeDb: number,
  hfDroopDb: number,
  fHighHz: number,
): FaultFeatures {
  return {
    rinOhm,
    routOhm,
    gainMidDb,
    gainLowDb: gainMidDb - lowShapeDb,
    gainRefDb: gainMidDb,
    gainHighDb: gainMidDb - hfDroopDb,
    lowShapeDb,
    hfDroopDb,
    fLowHz: 0,
    fHighHz,
    validMask: 0b11111,
  };
}

function codeOf(value: FaultFeatures, baseline: FaultFeatures | null = null): string {
  return classifyFault(value, baseline)?.code ?? 'NULL';
}

test('故障模板：ngspice 标称网表 14 个故障态', () => {
  assert.equal(codeOf(features(2161, 1927, 43.84, 9.3, 0.31, 0)), 'NONE');
  assert.equal(codeOf(features(15000, 2000, -51.88, 58.69, -24.07, 0)), 'R1_OPEN');
  assert.equal(codeOf(features(15.9, 4.4, -125.71, 39.09, -21.37, 0)), 'R1_SHORT');
  assert.equal(codeOf(features(30.8, 25.9, 16.6, 18.27, -0.31, 0)), 'R2O_R4S');
  assert.equal(codeOf(features(15.9, 2000, -155.92, 118.69, -48.51, 0)), 'R2_SHORT');
  assert.equal(codeOf(features(138, 66, -16.97, 0, 3.47, 200)), 'R3_OPEN');
  assert.equal(codeOf(features(2244, 0, -141.8, 9.62, -0.04, 0)), 'R3_SHORT');
  assert.equal(codeOf(features(11121, 2000, -51.09, 58.69, -24.07, 0)), 'R4_OPEN');
  assert.equal(codeOf(features(25.1, 15.9, 16.51, 18.34, -0.31, 0)), 'R2O_R4S');
  assert.equal(codeOf(features(1.5e11, 1918, -77.92, 56.95, -23, 0)), 'C1_OPEN');
  assert.equal(codeOf(features(10533, 1999, 5.86, 0, 0.37, 0)), 'C2_OPEN');
  assert.equal(codeOf(features(2106, 1924, 43.84, 4.72, 0.33, 0)), 'C2_DOUBLE');
  assert.equal(codeOf(features(2161, 1927, 43.85, 9.31, -0.04, 0)), 'C3_OPEN');
  assert.equal(codeOf(features(2161, 1927, 43.82, 9.29, 1.18, 87887)), 'C3_DOUBLE');
});

test('C1 翻倍在 100 Hz 以上不可观测：返回正常并带提示位', () => {
  const result = classifyFault(features(2159, 1927, 43.84, 9.21, 0.31, 0));
  assert.ok(result);
  assert.equal(result.code, 'NONE');
  assert.ok((result.flags & FAULT_FLAG_C1_DOUBLE_UNOBSERVABLE) !== 0);
});

test('基线用于区分 C3 开路与正常态', () => {
  const normal = features(2161, 1927, 43.84, 9.3, 0.31, 0);
  const open = features(2161, 1927, 43.85, 9.31, 0.1, 0);
  assert.equal(codeOf(open, normal), 'C3_OPEN');
});

test('没有扫频数据时返回 null', () => {
  assert.equal(
    diagnoseFault({ rinOhm: 2161, routOhm: 1927, points: [] }),
    null,
  );
});

test('extractFaultFeatures 与固件特征一致', () => {
  const points = [
    { freqHz: 100, gainDb: 34.54 },
    { freqHz: 200, gainDb: 39.1 },
    { freqHz: 500, gainDb: 42.2 },
    { freqHz: 1000, gainDb: 43.54 },
    { freqHz: 3000, gainDb: 43.81 },
    { freqHz: 10000, gainDb: 43.81 },
    { freqHz: 50000, gainDb: 43.51 },
    { freqHz: 100000, gainDb: 42.61 },
  ];
  const extracted = extractFaultFeatures({
    rinOhm: 2161,
    routOhm: 1927,
    points,
  });
  assert.ok(extracted);
  assert.ok(Math.abs(extracted.gainMidDb - 43.84) < 0.05);
  assert.ok(Math.abs(extracted.lowShapeDb - 9.3) < 0.06);
  assert.ok(Math.abs(extracted.hfDroopDb - 0.3) < 0.06);
  assert.ok(Math.abs(extracted.fLowHz - 331.5) < 10);
  assert.equal(extracted.fHighHz, 0);
});

test('中文标签与建议覆盖所有故障码', () => {
  for (const code of [
    'NONE',
    'R1_OPEN',
    'R1_SHORT',
    'R2_OPEN',
    'R2_SHORT',
    'R3_OPEN',
    'R3_SHORT',
    'R4_OPEN',
    'R4_SHORT',
    'C1_OPEN',
    'C2_OPEN',
    'C2_DOUBLE',
    'C3_OPEN',
    'C3_DOUBLE',
    'R2O_R4S',
    'UNKNOWN',
  ] as const) {
    assert.ok(faultLabelZh(code).length > 0, code);
    assert.ok(faultAdviceZh(code).length > 0, code);
  }
});
