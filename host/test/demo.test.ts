/**
 * 演示模式数据基线的回归测试。
 *
 * 断言值取自 docs/HARDWARE-WIRING.md §5 与 docs/DUT-ANALYSIS.md 的正常态
 * 网表值；容差留给 ADC 量化、1 kHz 处 C2 的 0.4 dB 滚降和确定性纹波。
 */

import assert from 'node:assert/strict';
import { test } from 'node:test';

import {
  DEFAULT_ANALYSIS_CONFIG,
  analyzeWaveform,
  diagnoseFault,
} from '../src/core/index.ts';
import {
  DEMO_BASELINE,
  DemoDevice,
  buildDemoSweep,
  buildDemoWaveform,
  demoTransfer,
} from '../web/demo.ts';
import { formatSweepCutoff, sweepRange } from '../web/ui.ts';

test('demoTransfer: 正常态低频/中频/高频基线', () => {
  const at100 = demoTransfer(100);
  const at1k = demoTransfer(1000);
  const at10k = demoTransfer(10_000);
  const at100k = demoTransfer(100_000);

  // 100 Hz 比中频低约 10 dB（C2 旁路极点 306 Hz）。
  assert.ok(at100.gainDb > 33 && at100.gainDb < 35, `${at100.gainDb}`);
  // 1 kHz 接近中频，相位是共射反相 + C2 低频超前，约 −163°。
  assert.ok(Math.abs(at1k.gainDb - 43.5) < 0.2, `${at1k.gainDb}`);
  assert.ok(Math.abs(at1k.phaseDeg + 163) < 0.5, `${at1k.phaseDeg}`);
  // 100 kHz 只比中频低约 1.2 dB，所以正常板的上限截止高于 100 kHz。
  const droop = at10k.gainDb - at100k.gainDb;
  assert.ok(Math.abs(droop - 1.23) < 0.2, `${droop}`);
  assert.ok(at100k.gainDb > at100.gainDb);
});

test('buildDemoSweep: 101 点对数扫频与正常态派生量', () => {
  const sweep = buildDemoSweep();
  assert.equal(sweep.points.length, 101);
  assert.ok(Math.abs(sweep.points[0]!.freqHz - 2) < 1e-6);
  assert.ok(Math.abs(sweep.points[100]!.freqHz - 1_000_000) < 1e-6);

  assert.equal(sweep.midGainDb, sweep.points.find((p) => p.freqHz === 1000)!.gainDb);
  assert.ok(sweep.cutoffHz > 170000 && sweep.cutoffHz < 200000);

  const at1k = sweep.points.reduce((best, point) =>
    Math.abs(point.freqHz - 1000) < Math.abs(best.freqHz - 1000) ? point : best,
  );
  assert.ok(Math.abs(at1k.inputVppMv - 5.127) < 1e-6);
  // 1 kHz 的 C2 滚降使输出略低于 804.7 mVpp 的标称值。
  assert.ok(at1k.outputVppMv > 750 && at1k.outputVppMv < 800, `${at1k.outputVppMv}`);
  assert.ok(at1k.phaseDeg > -165 && at1k.phaseDeg < -160);
});

test('buildDemoWaveform: ADC 侧幅度、直流偏置与相位', () => {
  const frame = buildDemoWaveform(7);
  assert.equal(frame.seq, 7);
  assert.equal(frame.samples.length, 800);

  for (const sample of frame.samples) {
    assert.ok(sample.ch1 >= 0 && sample.ch1 <= 4095);
    assert.ok(sample.ch2 >= 0 && sample.ch2 <= 4095);
  }

  const analysis = analyzeWaveform(frame.samples, DEFAULT_ANALYSIS_CONFIG);
  assert.ok(Math.abs(analysis.ch1Vpp * 1000 - 218.7) < 2, `${analysis.ch1Vpp}`);
  assert.ok(Math.abs(analysis.ch2Vpp * 1000 - 201.2) < 2, `${analysis.ch2Vpp}`);
  assert.ok(Math.abs(analysis.ch1Dc * 1000 - 1500) < 1, `${analysis.ch1Dc}`);
  assert.ok(Math.abs(analysis.ch2Dc * 1000 - 1502) < 1, `${analysis.ch2Dc}`);
  assert.ok(Math.abs(analysis.phaseDeg - 162.9) < 1, `${analysis.phaseDeg}`);
});

test('演示扫频与 Rin/Rout 能通过正常态模板', () => {
  const sweep = buildDemoSweep();
  const result = diagnoseFault(
    {
      rinOhm: DEMO_BASELINE.rinOhm,
      routOhm: DEMO_BASELINE.routOhm,
      points: sweep.points,
    },
    null,
  );

  assert.ok(result !== null);
  assert.equal(result.code, 'NONE');
  assert.ok(result.confidence >= 45, `${result.confidence}`);
  assert.ok(result.features.lowShapeDb > 9 && result.features.lowShapeDb < 11);
  assert.ok(result.features.hfDroopDb > 0.1 && result.features.hfDroopDb < 0.6);
  assert.equal(result.features.fHighHz, sweep.cutoffHz);
});

test('formatSweepCutoff: 上限在扫频范围外时显示 > 100 kHz', () => {
  const sweep = buildDemoSweep({ fMinHz: 100, fMaxHz: 100000, points: 61, settleMs: 10 });
  assert.equal(
    formatSweepCutoff({
      seq: 1,
      receivedAt: 0,
      points: sweep.points,
      midGainDb: sweep.midGainDb,
      cutoffHz: sweep.cutoffHz,
    }),
    '> 100 kHz',
  );
});

test('截止卡片使用收到的频点，只有窄频段缺少交点时才建议重扫', () => {
  const result = (fMaxHz: number) => ({
    ...buildDemoSweep({ fMinHz: 100, fMaxHz, points: 61, settleMs: 10 }),
    seq: 1,
    receivedAt: 0,
  });
  assert.deepEqual(sweepRange(result(100000)), {
    detail: '本次 100 Hz–100 kHz，未测到上限交点',
    canExtend: true,
  });
  const wide = result(250000);
  assert.deepEqual(sweepRange(wide), {
    detail: '本次 100 Hz–250 kHz',
    canExtend: false,
  });
  assert.ok(wide.cutoffHz > 100000 && wide.cutoffHz < 250000);
  assert.equal(sweepRange({ ...wide, cutoffHz: 0 }).canExtend, false);
});

test('F 保留诊断专用频段，独立于默认宽带扫频', { timeout: 2000 }, async () => {
  const frequencies: number[] = [];
  let highHz = 0;
  let finish!: () => void;
  const done = new Promise<void>((resolve) => { finish = resolve; });
  const device = new DemoDevice({
    timeScale: 0.01,
    emit(line) {
      if (/^\d+,/.test(line)) frequencies.push(Number(line.split(',')[0]));
      if (line.startsWith('@FAULT')) {
        highHz = Number(/\bfh=(\d+)/.exec(line)?.[1]);
        finish();
      }
    },
  });
  try {
    device.write('F\n');
    await done;
    assert.equal(frequencies.length, 31);
    assert.equal(frequencies[0], 100);
    assert.equal(frequencies.at(-1), 250000);
    assert.ok(highHz > 170000 && highHz < 210000, `fH=${highHz}`);
    assert.ok(frequencies.includes(1000));
  } finally {
    device.dispose();
  }
});
