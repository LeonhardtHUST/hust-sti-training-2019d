import assert from 'node:assert/strict';
import { test } from 'node:test';

import {
  SWEEP_CSV_HEADER,
  SweepAssembler,
  isSweepHeader,
  parseSweepPoint,
} from '../src/core/index.ts';
import type { SweepPoint } from '../src/core/index.ts';

function point(
  freqHz: number,
  gainDb: number,
  inputVppMv = 1000,
  outputVppMv = 1000,
): SweepPoint {
  return {
    freqHz,
    inputVppMv,
    outputVppMv,
    gainDb,
    phaseDeg: -12.5,
  };
}

test('isSweepHeader: 识别表头并容忍 BOM / 空格 / 大小写', () => {
  assert.equal(isSweepHeader(SWEEP_CSV_HEADER), true);
  assert.equal(
    isSweepHeader('\uFEFFFreq_Hz, Input_Vpp_Mv,output_vpp_mv,GAIN_DB,phase_deg'),
    true,
  );
  assert.equal(isSweepHeader('freq_hz,input_vpp_mv,output_vpp_mv,gain_db'), false);
  assert.equal(isSweepHeader('freq_hz,input_vpp_mv,output_vpp_mv,gain_db,phase_deg,extra'), false);
  assert.equal(isSweepHeader('freq_hz,input_vpp_mv,output_vpp_mv,gain_db,phase'), false);
});

test('parseSweepPoint: 解析 5 个数值字段', () => {
  assert.deepEqual(parseSweepPoint('100, 1234, 5678, 13.25, 45.0'), {
    freqHz: 100,
    inputVppMv: 1234,
    outputVppMv: 5678,
    gainDb: 13.25,
    phaseDeg: 45,
  });
  assert.deepEqual(parseSweepPoint('  1000 ,0,0,-3.5,-60 '), {
    freqHz: 1000,
    inputVppMv: 0,
    outputVppMv: 0,
    gainDb: -3.5,
    phaseDeg: -60,
  });
});

test('parseSweepPoint: 拒绝非法字段与取值', () => {
  assert.equal(parseSweepPoint('100,1000,1000,0,0,1'), null);
  assert.equal(parseSweepPoint('0,1000,1000,0,0'), null);
  assert.equal(parseSweepPoint('-1,1000,1000,0,0'), null);
  assert.equal(parseSweepPoint('100,-1,1000,0,0'), null);
  assert.equal(parseSweepPoint('100,1000,1000,nan,0'), null);
  assert.equal(parseSweepPoint('100,1000,1000,0,Infinity'), null);
  assert.equal(parseSweepPoint('100,,1000,0,0'), null);
  assert.equal(parseSweepPoint('100,1000,1000,0'), null);
});

test('SweepAssembler: finish 计算中频增益与 -3 dB 插值', () => {
  const assembler = new SweepAssembler();

  assembler.pushPoint(point(100, 0, 1000, 1000));
  assembler.pushPoint(point(1000, 0, 1000, 1000));
  assembler.pushPoint(point(10000, -20, 1000, 100));

  assert.equal(assembler.count, 3);
  const result = assembler.finish();
  assert.notEqual(result, null);
  assert.equal(result!.seq, 1);
  assert.equal(result!.points.length, 3);
  assert.equal(result!.midGainDb, 0);
  // 0 -> -20 dB 之间跨过 -3 dB：t = 0.15，f = 10^(3 + 0.15)。
  assert.ok(Math.abs(result!.cutoffHz - 10 ** 3.15) < 1e-9);
  assert.ok(result!.receivedAt > 0);

  assert.equal(assembler.count, 0);
  assert.equal(assembler.finish(), null);
});

test('SweepAssembler: 忽略非法点、reset 丢弃数据', () => {
  const assembler = new SweepAssembler();

  assembler.pushPoint(point(0, 0));
  assembler.pushPoint(point(100, Number.NaN));
  assembler.pushPoint({ ...point(100, 0), inputVppMv: -1 });
  assert.equal(assembler.count, 0);
  assert.equal(assembler.finish(), null);

  assembler.pushPoint(point(100, 0));
  assembler.reset();
  assert.equal(assembler.count, 0);
  assert.equal(assembler.finish(), null);
});

test('SweepAssembler: 多次 finish 的 seq 递增', () => {
  const assembler = new SweepAssembler();

  assembler.pushPoint(point(100, 0));
  assert.equal(assembler.finish()!.seq, 1);

  assembler.pushPoint(point(200, 0));
  assert.equal(assembler.finish()!.seq, 2);
});
