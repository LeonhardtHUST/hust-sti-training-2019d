import assert from 'node:assert/strict';
import { test } from 'node:test';

import {
  ProtocolRouter,
  SWEEP_CSV_HEADER,
  type RoutingEvent,
} from '../src/core/index.ts';

function types(events: RoutingEvent[]): string[] {
  return events.map((event) => event.type);
}

test('ProtocolRouter: 空行与未知行', () => {
  const router = new ProtocolRouter({ samplesPerFrame: 2 });

  assert.deepEqual(router.pushLine(''), []);
  assert.deepEqual(router.pushLine('   '), []);

  const events = router.pushLine('debug text');
  assert.deepEqual(types(events), ['ignored']);
  assert.equal(events[0]!.type === 'ignored' ? events[0]!.line : '', 'debug text');

  const badSample = router.pushLine('4096,1');
  assert.deepEqual(types(badSample), ['ignored']);
});

test('ProtocolRouter: 两个采样点拼成一帧，控制行清空半帧', () => {
  const router = new ProtocolRouter({ samplesPerFrame: 2 });

  const first = router.pushLine('1, 2');
  assert.deepEqual(types(first), ['sample']);
  assert.deepEqual(first[0]!.type === 'sample' ? first[0]!.sample : null, {
    ch1: 1,
    ch2: 2,
  });

  const second = router.pushLine('4095,0');
  assert.deepEqual(types(second), ['sample', 'waveform']);
  const frameEvent = second[1]!;
  assert.equal(frameEvent.type, 'waveform');
  if (frameEvent.type === 'waveform') {
    assert.equal(frameEvent.frame.seq, 1);
    assert.deepEqual(frameEvent.frame.samples, [
      { ch1: 1, ch2: 2 },
      { ch1: 4095, ch2: 0 },
    ]);
  }

  router.pushLine('3,4');
  router.pushLine('@OK C');
  const afterControl = router.pushLine('5,6');
  assert.deepEqual(types(afterControl), ['sample']);
});

test('ProtocolRouter: 扫频表头、数据点与 finishSweep', () => {
  const router = new ProtocolRouter({ samplesPerFrame: 2 });

  assert.deepEqual(types(router.pushLine(SWEEP_CSV_HEADER)), ['sweep-header']);

  const first = router.pushLine('100,1000,1000,0,0');
  assert.deepEqual(types(first), ['sweep-point']);

  router.pushLine('1000,1000,1000,0,-30');
  router.pushLine('10000,1000,100,-20,-60');

  const end = router.finishSweep();
  assert.notEqual(end, null);
  assert.equal(end!.type, 'sweep-end');
  if (end!.type === 'sweep-end') {
    assert.equal(end!.result.points.length, 3);
    assert.equal(end!.result.midGainDb, 0);
    assert.ok(Math.abs(end!.result.cutoffHz - 10 ** 3.15) < 1e-9);
  }

  assert.equal(router.finishSweep(), null);
});

test('ProtocolRouter: 新表头先补 sweep-end，再开始新扫频', () => {
  const router = new ProtocolRouter({ samplesPerFrame: 2 });

  router.pushLine(SWEEP_CSV_HEADER);
  router.pushLine('100,1000,1000,0,0');

  const events = router.pushLine(SWEEP_CSV_HEADER);
  assert.deepEqual(types(events), ['sweep-end', 'sweep-header']);
  if (events[0]!.type === 'sweep-end') {
    assert.equal(events[0]!.result.points.length, 1);
  }
});

test('ProtocolRouter: 2 字段波形行先结束扫频', () => {
  const router = new ProtocolRouter({ samplesPerFrame: 2 });

  router.pushLine(SWEEP_CSV_HEADER);
  router.pushLine('100,1000,1000,0,0');

  const first = router.pushLine('1,2');
  assert.deepEqual(types(first), ['sweep-end', 'sample']);

  const second = router.pushLine('3,4');
  assert.deepEqual(types(second), ['sample', 'waveform']);
});

test('ProtocolRouter: 控制行不结束扫频', () => {
  const router = new ProtocolRouter({ samplesPerFrame: 2 });

  router.pushLine(SWEEP_CSV_HEADER);
  router.pushLine('100,1000,1000,0,0');

  const control = router.pushLine('@STATUS state=RUN,points=1,target=61,cutoff_hz=0');
  assert.deepEqual(types(control), ['control']);
  if (control[0]!.type === 'control' && control[0]!.message.kind === 'status') {
    assert.equal(control[0]!.message.state, 'RUN');
    assert.equal(control[0]!.message.points, 1);
    assert.equal(control[0]!.message.target, 61);
  }

  assert.deepEqual(types(router.pushLine('1000,1000,1000,0,0')), ['sweep-point']);
  const end = router.finishSweep();
  assert.equal(end!.type === 'sweep-end' ? end!.result.points.length : 0, 2);
});

test('ProtocolRouter: 表头丢弃未完成波形半帧', () => {
  const router = new ProtocolRouter({ samplesPerFrame: 2 });

  router.pushLine('1,2');
  assert.deepEqual(types(router.pushLine(SWEEP_CSV_HEADER)), ['sweep-header']);

  router.pushLine('3,4');
  const resumed = router.pushLine('5,6');
  assert.deepEqual(types(resumed), ['sample', 'waveform']);
});

test('ProtocolRouter: reset 清空扫频与半帧', () => {
  const router = new ProtocolRouter({ samplesPerFrame: 2 });

  router.pushLine(SWEEP_CSV_HEADER);
  router.pushLine('100,1000,1000,0,0');
  router.pushLine('1,2');

  router.reset();
  assert.equal(router.finishSweep(), null);

  assert.deepEqual(types(router.pushLine('3,4')), ['sample']);
  assert.deepEqual(types(router.pushLine('5,6')), ['sample', 'waveform']);
});
