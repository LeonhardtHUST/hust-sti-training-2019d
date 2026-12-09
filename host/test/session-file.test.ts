import assert from 'node:assert/strict';
import { test } from 'node:test';

import { parseSessionFile } from '../src/core/index.ts';
import type { SessionSnapshot } from '../src/core/index.ts';

function snapshot(): SessionSnapshot {
  return {
    exportedAt: '2026-12-09T12:00:00.000Z',
    demo: false,
    protocol: '2019D USB CDC',
    config: {
      vref: 3.3,
      frontendScale: 10,
      fullScale: 4096,
      samplesPerPeriod: 4,
      samplesPerFrame: 8,
      sweep: { fMinHz: 100, fMaxHz: 100000, points: 3, settleMs: 10 },
      doubleClickMs: 450,
    },
    firmwareVersion: '1.2.3',
    deviceState: 'REPORT',
    resistance: { rinOhm: 2060, routOhm: 2820 },
    counters: { sampleLines: 8, waveformFrames: 1, sweepPoints: 3 },
    waveform: {
      seq: 7,
      receivedAt: 1234,
      samples: [
        { ch1: 100, ch2: 200 },
        { ch1: 110, ch2: 190 },
        { ch1: 120, ch2: 180 },
        { ch1: 130, ch2: 170 },
        { ch1: 120, ch2: 160 },
        { ch1: 110, ch2: 150 },
        { ch1: 100, ch2: 140 },
        { ch1: 90, ch2: 130 },
      ],
      analysis: null,
    },
    sweep: {
      points: [
        { freqHz: 100, inputVppMv: 1000, outputVppMv: 1000, gainDb: 0, phaseDeg: 0 },
        { freqHz: 1000, inputVppMv: 1000, outputVppMv: 1000, gainDb: 0, phaseDeg: -10 },
        { freqHz: 10000, inputVppMv: 1000, outputVppMv: 100, gainDb: -20, phaseDeg: -90 },
      ],
      midGainDb: 0,
      cutoffHz: 1234.5,
      complete: true,
    },
  };
}

test('parseSessionFile: 还原波形、扫频、电阻与换算参数', () => {
  const parsed = parseSessionFile(JSON.stringify(snapshot()));
  assert.equal(parsed.ok, true);
  if (!parsed.ok) {
    return;
  }

  const { session } = parsed;
  assert.equal(session.firmwareVersion, '1.2.3');
  assert.equal(session.deviceState, 'REPORT');
  assert.equal(session.demo, false);
  assert.deepEqual(session.resistance, { rinOhm: 2060, routOhm: 2820 });
  assert.deepEqual(session.config, {
    vref: 3.3,
    frontendScale: 10,
    fullScale: 4096,
    samplesPerPeriod: 4,
  });
  assert.deepEqual(session.sweepConfig, {
    fMinHz: 100,
    fMaxHz: 100000,
    points: 3,
    settleMs: 10,
  });
  assert.equal(session.samplesPerFrame, 8);
  assert.equal(session.doubleClickMs, 450);

  assert.equal(session.waveform!.samples.length, 8);
  assert.equal(session.waveform!.seq, 7);
  assert.equal(session.waveform!.receivedAt, 1234);

  assert.equal(session.sweep!.points.length, 3);
  assert.equal(session.sweep!.midGainDb, 0);
  // 统计量按频点重算，不采用文件里的 1234.5。
  assert.ok(Math.abs(session.sweep!.cutoffHz - 10 ** 3.15) < 1e-9);
  assert.equal(
    session.sweep!.receivedAt,
    Date.parse('2026-12-09T12:00:00.000Z'),
  );
  assert.deepEqual(session.warnings, []);
});

test('parseSessionFile: 只有扫频记录也能导入', () => {
  const data = snapshot();
  data.waveform = null;

  const parsed = parseSessionFile(JSON.stringify(data));
  assert.equal(parsed.ok, true);
  if (!parsed.ok) {
    return;
  }

  assert.equal(parsed.session.waveform, null);
  assert.equal(parsed.session.sweep!.points.length, 3);
});

test('parseSessionFile: 非法频点被跳过，非法波形被忽略但保留扫频', () => {
  const data = snapshot();
  data.waveform = {
    seq: 1,
    receivedAt: 1,
    samples: [
      { ch1: 100, ch2: 200 },
      { ch1: 'bad' as unknown as number, ch2: 0 },
    ],
    analysis: null,
  };
  data.sweep!.points.push({
    freqHz: 0,
    inputVppMv: 1000,
    outputVppMv: 1000,
    gainDb: 0,
    phaseDeg: 0,
  });

  const parsed = parseSessionFile(JSON.stringify(data));
  assert.equal(parsed.ok, true);
  if (!parsed.ok) {
    return;
  }

  assert.equal(parsed.session.waveform, null);
  assert.equal(parsed.session.sweep!.points.length, 3);
  assert.ok(
    parsed.session.warnings.some((warning) => warning.includes('波形样本')),
  );
  assert.ok(
    parsed.session.warnings.some((warning) => warning.includes('频点非法')),
  );
});

test('parseSessionFile: 非法换算参数与扫频参数降级并给出提示', () => {
  const data = snapshot();
  data.config.vref = 0;
  data.config.sweep = { fMinHz: 0, fMaxHz: 1, points: 1, settleMs: 0 };

  const parsed = parseSessionFile(JSON.stringify(data));
  assert.equal(parsed.ok, true);
  if (!parsed.ok) {
    return;
  }

  assert.equal(parsed.session.config, null);
  assert.equal(parsed.session.sweepConfig, null);
  assert.ok(
    parsed.session.warnings.some((warning) => warning.includes('VREF')),
  );
  assert.ok(
    parsed.session.warnings.some((warning) => warning.includes('扫频参数')),
  );
});

test('parseSessionFile: 非 JSON、非对象或没有数据时拒绝', () => {
  const broken = parseSessionFile('{oops');
  assert.equal(broken.ok, false);
  if (!broken.ok) {
    assert.match(broken.error, /不是合法的 JSON/u);
  }

  const array = parseSessionFile('[]');
  assert.equal(array.ok, false);
  if (!array.ok) {
    assert.match(array.error, /顶层必须是 JSON 对象/u);
  }

  const empty = parseSessionFile(
    JSON.stringify({ waveform: null, sweep: null }),
  );
  assert.equal(empty.ok, false);
  if (!empty.ok) {
    assert.match(empty.error, /没有可显示的波形或扫频数据/u);
  }
});
