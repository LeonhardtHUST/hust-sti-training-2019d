import assert from 'node:assert/strict';
import { test } from 'node:test';

import {
  DEFAULT_SWEEP_CONFIG,
  DOUBLE_CLICK_LEVELS,
  DOUBLE_CLICK_LIMITS,
  SWEEP_LIMITS,
  SWEEP_PRESETS,
  clickTestCommand,
  doubleClickCommand,
  estimateSweepMs,
  sweepFrequencies,
  matchSweepPreset,
  sweepConfigCommand,
  validateSweepConfig,
} from '../src/core/index.ts';

test('默认扫频参数在允许范围内', () => {
  assert.equal(validateSweepConfig(DEFAULT_SWEEP_CONFIG), null);
  assert.equal(sweepFrequencies(DEFAULT_SWEEP_CONFIG)[95], 518861);
  assert.equal(estimateSweepMs(DEFAULT_SWEEP_CONFIG), 9461);
  assert.ok(DEFAULT_SWEEP_CONFIG.fMinHz >= SWEEP_LIMITS.minHz);
  assert.ok(DEFAULT_SWEEP_CONFIG.fMaxHz <= SWEEP_LIMITS.maxHz);
  assert.ok(DEFAULT_SWEEP_CONFIG.points <= SWEEP_LIMITS.maxPoints);
});

test('所有预设都合法且可反查', () => {
  for (const preset of SWEEP_PRESETS) {
    assert.equal(validateSweepConfig(preset.config), null, preset.id);
    assert.equal(matchSweepPreset(preset.config)?.id, preset.id);
  }
});

test('validateSweepConfig: 范围、点数与稳定等待', () => {
  assert.match(
    validateSweepConfig({ ...DEFAULT_SWEEP_CONFIG, fMinHz: 1 }) ?? '',
    /2–1000000 Hz/u,
  );
  assert.match(
    validateSweepConfig({ ...DEFAULT_SWEEP_CONFIG, fMaxHz: 1000001 }) ?? '',
    /2–1000000 Hz/u,
  );
  assert.match(
    validateSweepConfig({ ...DEFAULT_SWEEP_CONFIG, fMinHz: 1000, fMaxHz: 1000 }) ?? '',
    /起始频率/u,
  );
  assert.match(
    validateSweepConfig({ ...DEFAULT_SWEEP_CONFIG, points: 1 }) ?? '',
    /2–128/u,
  );
  assert.match(
    validateSweepConfig({ ...DEFAULT_SWEEP_CONFIG, points: 129 }) ?? '',
    /2–128/u,
  );
  assert.match(
    validateSweepConfig({ ...DEFAULT_SWEEP_CONFIG, points: 61.5 }) ?? '',
    /2–128/u,
  );
  assert.match(
    validateSweepConfig({ ...DEFAULT_SWEEP_CONFIG, settleMs: 4 }) ?? '',
    /5–200/u,
  );
  assert.match(
    validateSweepConfig({ ...DEFAULT_SWEEP_CONFIG, settleMs: 201 }) ?? '',
    /5–200/u,
  );
});

test('validateSweepConfig: 预计时间超限时拒绝', () => {
  assert.match(
    validateSweepConfig({
      fMinHz: 100,
      fMaxHz: 100000,
      points: 128,
      settleMs: 200,
    }) ?? '',
    /超过 20 s/u,
  );
});

test('estimateSweepMs 随点数和稳定等待单调增加', () => {
  const base = { fMinHz: 100, fMaxHz: 100000, settleMs: 10 };
  assert.ok(estimateSweepMs({ ...base, points: 61 }) > 0);
  assert.ok(
    estimateSweepMs({ ...base, points: 121 }) >
      estimateSweepMs({ ...base, points: 61 }),
  );
  assert.ok(
    estimateSweepMs({ ...base, points: 61, settleMs: 20 }) >
      estimateSweepMs({ ...base, points: 61, settleMs: 10 }),
  );
});

test('命令编码与双击窗口夹取', () => {
  assert.equal(
    sweepConfigCommand({ fMinHz: 100, fMaxHz: 100000, points: 61, settleMs: 10 }),
    'W 100 100000 61 10',
  );
  assert.equal(doubleClickCommand(450), 'D 450');
  assert.equal(doubleClickCommand(10), `D ${DOUBLE_CLICK_LIMITS.minMs}`);
  assert.equal(doubleClickCommand(9999), `D ${DOUBLE_CLICK_LIMITS.maxMs}`);
  assert.equal(doubleClickCommand(455.6), 'D 456');
  assert.equal(clickTestCommand(true), 'T 1');
  assert.equal(clickTestCommand(false), 'T 0');
});

test('双击挡位都落在固件允许范围', () => {
  assert.ok(DOUBLE_CLICK_LEVELS.length >= 3);
  for (const level of DOUBLE_CLICK_LEVELS) {
    assert.ok(level.ms >= DOUBLE_CLICK_LIMITS.minMs);
    assert.ok(level.ms <= DOUBLE_CLICK_LIMITS.maxMs);
  }
  assert.ok(
    DOUBLE_CLICK_LEVELS.some((level) => level.ms === DOUBLE_CLICK_LIMITS.defaultMs),
  );
});

test('全频段默认命令与低频时长限制', () => {
  assert.equal(sweepConfigCommand(DEFAULT_SWEEP_CONFIG), 'W 2 1000000 101 10');
  assert.equal(estimateSweepMs({ fMinHz: 10, fMaxHz: 20, points: 2, settleMs: 5 }), 360);
  assert.match(validateSweepConfig({ ...DEFAULT_SWEEP_CONFIG, fMaxHz: 11 }) ?? '', /整数频率/u);
});

test('整数频点严格递增，保留端点与 1 kHz', () => {
  for (const config of [
    ...SWEEP_PRESETS.map((p) => p.config),
    { fMinHz: 998, fMaxHz: 1008, points: 11, settleMs: 10 },
    { fMinHz: 900, fMaxHz: 1001, points: 102, settleMs: 10 },
  ]) {
    const frequencies = sweepFrequencies(config);
    assert.equal(frequencies.length, config.points);
    assert.equal(frequencies[0], config.fMinHz);
    assert.equal(frequencies.at(-1), config.fMaxHz);
    assert.ok(frequencies.includes(1000));
    assert.ok(frequencies.every((hz, i) => i === 0 || hz > frequencies[i - 1]!));
  }
});
