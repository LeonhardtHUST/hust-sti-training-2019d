import assert from 'node:assert/strict';
import { test } from 'node:test';
import { crc32 } from 'node:zlib';
import { buildSessionZip } from '../src/core/export/session-zip.ts';
import { parseSessionFile, type SessionSnapshot } from '../src/core/import/session-file.ts';
import { parseSweepCsvFile } from '../src/core/import/sweep-file.ts';
import { buildDemoSweep, buildDemoWaveform } from '../web/demo.ts';

function session(): SessionSnapshot {
  return {
    exportedAt: '2026-10-01T00:00:00.000Z',
    demo: true,
    protocol: '2019D USB CDC',
    firmwareVersion: 'mock/1',
    deviceState: 'IDLE',
    resistance: { rinOhm: 2060, routOhm: 2820 },
    counters: { sampleLines: 800, waveformFrames: 1, sweepPoints: 101 },
    config: {
      vref: 3, frontendScale: 1, fullScale: 4096,
      samplesPerFrame: 800, samplesPerPeriod: 400, doubleClickMs: 450,
      sweep: { fMinHz: 100, fMaxHz: 250000, points: 31, settleMs: 5 },
    },
    waveform: { ...buildDemoWaveform(1), analysis: null },
    sweep: { ...buildDemoSweep(), complete: true },
  };
}

// 独立从中央目录定位每个 STORE 条目，再用 Node 的 zlib 校验 CRC。
function unpack(data: Uint8Array): Map<string, string> {
  const files = new Map<string, string>();
  const zip = Buffer.from(data);
  const end = zip.length - 22;
  assert.equal(zip.readUInt32LE(end), 0x06054b50);
  const count = zip.readUInt16LE(end + 10);
  let pointer = zip.readUInt32LE(end + 16);
  assert.equal(pointer + zip.readUInt32LE(end + 12), end);
  for (let i = 0; i < count; i++) {
    assert.equal(zip.readUInt32LE(pointer), 0x02014b50);
    const nameLength = zip.readUInt16LE(pointer + 28);
    const name = zip.toString('utf8', pointer + 46, pointer + 46 + nameLength);
    const local = zip.readUInt32LE(pointer + 42);
    assert.equal(zip.readUInt32LE(local), 0x04034b50);
    assert.equal(zip.readUInt16LE(local + 8), 0);
    assert.equal(zip.toString('utf8', local + 30, local + 30 + nameLength), name);
    const size = zip.readUInt32LE(pointer + 24);
    const start = local + 30 + nameLength + zip.readUInt16LE(local + 28);
    const bytes = zip.subarray(start, start + size);
    assert.equal(crc32(bytes), zip.readUInt32LE(pointer + 16));
    assert.equal(crc32(bytes), zip.readUInt32LE(local + 14));
    files.set(name, bytes.toString('utf8'));
    pointer += 46 + nameLength;
  }
  assert.equal(pointer, end);
  assert.equal(files.size, count);
  return files;
}

test('ZIP 保留会话、可回放 CSV 与独立 SVG，按原始点重算截止', () => {
  const data = session();
  data.sweep!.cutoffHz = 4567;
  const files = unpack(buildSessionZip(data));
  const json = files.get('session.json')!;
  assert.deepEqual(JSON.parse(json), data);
  assert.ok(parseSessionFile(json).ok);
  assert.equal(files.get('waveform.csv')!.trim().split('\r\n').length, 801);
  const csv = parseSweepCsvFile(files.get('sweep.csv')!);
  assert.ok(csv.ok);
  assert.equal(csv.data.points.length, 101);
  assert.ok(csv.data.cutoffHz > 170000);
  const report = files.get('report.md')!;
  assert.match(report, /演示数据/);
  assert.match(report, /2–1000000 Hz/);
  assert.ok(report.includes(csv.data.cutoffHz.toFixed(3)));
  assert.match(files.get('diagnosis-prompt.md')!, /1–2 kHz/);
  for (const name of ['waveform.svg', 'bode.svg']) {
    const image = files.get(name)!;
    assert.ok(image.startsWith('<svg'));
    assert.equal(image.match(/<polyline/g)?.length, 2);
    assert.doesNotMatch(image, /NaN|Infinity|<script|href=/);
    assert.ok(report.includes(`(${name})`));
  }
});

test('ZIP 可导出未完成的单点扫频或单独的平直波形，无缺失资源链接', () => {
  const data = session();
  const frame = data.waveform!;
  data.waveform = null;
  data.sweep!.complete = false;
  data.sweep!.points = data.sweep!.points.slice(0, 1);
  const sweep = unpack(buildSessionZip(data));
  assert.equal(sweep.has('waveform.svg'), false);
  assert.doesNotMatch(sweep.get('report.md')!, /waveform\.svg/);
  assert.match(sweep.get('report.md')!, /部分频点/);
  assert.match(sweep.get('report.md')!, /未覆盖 1 kHz/);
  assert.doesNotMatch(sweep.get('bode.svg')!, /NaN|Infinity/);
  data.sweep = null;
  data.waveform = { ...frame, samples: [{ ch1: 0, ch2: 0 }] };
  const waveform = unpack(buildSessionZip(data));
  assert.equal(waveform.has('sweep.csv'), false);
  assert.doesNotMatch(waveform.get('report.md')!, /bode\.svg/);
  assert.doesNotMatch(waveform.get('waveform.svg')!, /NaN|Infinity/);
});

test('可疑会话仍可导出，报告优先展示贴轨、毫伏取整与阈值回升', () => {
  const data = session();
  data.demo = false;
  data.source = 'serial';
  data.sweep!.receivedAt = Date.parse(data.exportedAt);
  data.waveform!.samples.fill({ ch1: 0, ch2: 0 }, 3);
  data.sweep!.points = [
    { freqHz: 1000, gainDb: 40 },
    { freqHz: 1500, gainDb: 37 },
    { freqHz: 2000, gainDb: 39 },
  ].map((point) => ({ ...point, inputVppMv: 0, outputVppMv: 20, phaseDeg: 0 }));
  const files = unpack(buildSessionZip(data));
  const report = files.get('report.md')!;
  assert.match(report, /797\/800/);
  assert.match(report, /起始采样点/);
  assert.match(files.get('waveform.svg')!, /前 32 点放大/);
  assert.match(report, /回升/);
  assert.match(report, /不能证明模拟信号为零/);
  assert.ok(report.indexOf('数据质量告警') < report.indexOf('单次采集'));
  assert.match(report, /不可信/);
  assert.match(report, /1500 Hz/);
  assert.match(report, /serial/);
  assert.ok(report.includes('接收时间 ' + data.exportedAt));
});
