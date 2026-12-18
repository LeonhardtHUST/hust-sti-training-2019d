import assert from 'node:assert/strict';
import { test } from 'node:test';

import {
  FAULT_CODES,
  FAULT_FLAG_AMBIGUOUS,
  FAULT_FLAG_C1_DOUBLE_UNOBSERVABLE,
  FAULT_VALID_ROUT,
  FAULT_VALID_RIN,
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

test('三板矩阵覆盖八种单电阻故障，Rout 缺失时保留候选组', () => {
  for (const [rin, rout, gain, code] of [
    [15001.6, 0, -120, 'R1_OPEN'],
    [16, 0, -109.8, 'R1S_R2S'],
    [122.7, 1070.2, -0.2, 'R2O_R4S'],
    [16, 0, -120, 'R1S_R2S'],
    [191, 0, -35.2, 'R3_OPEN'],
    [2175.9, 0, -120, 'R3_SHORT'],
    [11122, 0, -120, 'R4_OPEN'],
    [104.4, 0, -120, 'R2O_R4S'],
  ] as const) {
    const sample = features(rin, rout, gain, 0, 0, 0);
    if (!rout) sample.validMask &= ~FAULT_VALID_ROUT;
    const result = classifyFault(sample);
    assert.equal(result?.code, code);
    assert.ok(result);
    assert.equal(Boolean(result.flags & FAULT_FLAG_AMBIGUOUS), code === 'R1S_R2S' || code === 'R2O_R4S');
  }
});

test('电阻证据不足时保留未知，避免以噪声形状猜测故障', () => {
  assert.equal(codeOf(features(60, 0, -120, 0, 0, 0)), 'UNKNOWN');
  const missing = features(0, 1500, -120, 0, 0, 0);
  missing.validMask &= ~FAULT_VALID_RIN;
  assert.equal(codeOf(missing), 'UNKNOWN');
});

test('正常与电容故障的频响判定', () => {
  assert.equal(codeOf(features(2064.1, 2817.8, 43.9, 9.3, 0.31, 0)), 'NONE');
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
  assert.ok(Math.abs(extracted.gainMidDb - 43.54) < 0.05);
  assert.ok(Math.abs(extracted.lowShapeDb - 9.0) < 0.06);
  assert.ok(Math.abs(extracted.hfDroopDb - 0.3) < 0.06);
  assert.ok(Math.abs(extracted.fLowHz - 306) < 10);
  assert.equal(extracted.fHighHz, 0);
});

test('中文标签与建议覆盖所有故障码', () => {
  for (const code of FAULT_CODES) {
    assert.ok(faultLabelZh(code).length > 0, code);
    assert.ok(faultAdviceZh(code).length > 0, code);
  }
});
