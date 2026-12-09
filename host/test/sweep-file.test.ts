import assert from 'node:assert/strict';
import { test } from 'node:test';

import {
  SWEEP_EXPORT_HEADER,
  isSweepFileHeader,
  parseSweepCsvFile,
} from '../src/core/index.ts';

test('isSweepFileHeader: 兼容固件 5 列与上位机 7 列', () => {
  assert.equal(
    isSweepFileHeader('freq_hz,input_vpp_mv,output_vpp_mv,gain_db,phase_deg'),
    true,
  );
  assert.equal(isSweepFileHeader(SWEEP_EXPORT_HEADER), true);
  assert.equal(
    isSweepFileHeader(
      '\uFEFFFreq_Hz, Input_Vpp_Mv,output_vpp_mv,GAIN_DB,phase_deg,extra',
    ),
    true,
  );
  assert.equal(
    isSweepFileHeader('freq_hz,input_vpp_mv,output_vpp_mv,gain_db'),
    false,
  );
  assert.equal(
    isSweepFileHeader('freq_hz,input_vpp_mv,output_vpp_mv,gain_db,phase'),
    false,
  );
});

test('parseSweepCsvFile: 解析上位机 7 列导出文件并重算截止频率', () => {
  const text = [
    SWEEP_EXPORT_HEADER,
    '100,1000,1000,0,0,0,1234.5',
    '1000,1000,1000,0,0,0,1234.5',
    '10000,1000,100,-20,-90,-20,1234.5',
  ].join('\r\n');

  const parsed = parseSweepCsvFile(text);
  assert.equal(parsed.ok, true);
  if (!parsed.ok) {
    return;
  }

  assert.equal(parsed.data.points.length, 3);
  assert.equal(parsed.data.ignoredRows, 0);
  assert.equal(parsed.data.midGainDb, 0);
  // 0 -> -20 dB 跨过 -3 dB：f = 10^(3 + 0.15)，不采用文件里过期的 1234.5。
  assert.ok(Math.abs(parsed.data.cutoffHz - 10 ** 3.15) < 1e-9);
  assert.deepEqual(parsed.data.points[2], {
    freqHz: 10000,
    inputVppMv: 1000,
    outputVppMv: 100,
    gainDb: -20,
    phaseDeg: -90,
  });
});

test('parseSweepCsvFile: 容忍 BOM、空行、字段空格与 5 列固件格式', () => {
  const text =
    '\uFEFFfreq_hz,input_vpp_mv,output_vpp_mv,gain_db,phase_deg\r\n' +
    '\r\n' +
    ' 100 , 1234 , 5678 , 13.25 , 45.0 \r\n' +
    '1000,1234,5678,13.25,45.0\r\n';

  const parsed = parseSweepCsvFile(text);
  assert.equal(parsed.ok, true);
  if (!parsed.ok) {
    return;
  }

  assert.equal(parsed.data.points.length, 2);
  assert.equal(parsed.data.points[0]!.freqHz, 100);
  assert.equal(parsed.data.points[0]!.gainDb, 13.25);
  assert.equal(parsed.data.ignoredRows, 0);
});

test('parseSweepCsvFile: 跳过非法行并计数', () => {
  const text = [
    'freq_hz,input_vpp_mv,output_vpp_mv,gain_db,phase_deg',
    '100,1000,1000,0,0',
    '0,1000,1000,0,0',
    '200,1000,1000,nan,0',
    '300,1000,1000',
    '400,1000,1000,-3,-10',
  ].join('\n');

  const parsed = parseSweepCsvFile(text);
  assert.equal(parsed.ok, true);
  if (!parsed.ok) {
    return;
  }

  assert.equal(parsed.data.points.length, 2);
  assert.equal(parsed.data.ignoredRows, 3);
});

test('parseSweepCsvFile: 表头或数据缺失时给出可读错误', () => {
  const empty = parseSweepCsvFile('');
  assert.equal(empty.ok, false);
  if (!empty.ok) {
    assert.match(empty.error, /文件为空/u);
  }

  const wrongHeader = parseSweepCsvFile(
    'freq_hz,input_vpp_mv,output_vpp_mv,gain_db\n100,1,2,3',
  );
  assert.equal(wrongHeader.ok, false);
  if (!wrongHeader.ok) {
    assert.match(wrongHeader.error, /缺少扫频 CSV 表头/u);
  }

  const headerOnly = parseSweepCsvFile(
    'freq_hz,input_vpp_mv,output_vpp_mv,gain_db,phase_deg\n',
  );
  assert.equal(headerOnly.ok, false);
  if (!headerOnly.ok) {
    assert.match(headerOnly.error, /没有有效的扫频数据行/u);
  }
});
