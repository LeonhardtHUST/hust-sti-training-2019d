import assert from 'node:assert/strict';
import { test } from 'node:test';

import { WaveformAssembler } from '../src/core/index.ts';

test('WaveformAssembler: 默认 800 点拼成一帧', () => {
  const assembler = new WaveformAssembler();

  for (let index = 0; index < 799; index += 1) {
    assert.equal(assembler.pushSample({ ch1: index, ch2: 4095 - index }), null);
  }
  assert.equal(assembler.pending, 799);

  const frame = assembler.pushSample({ ch1: 799, ch2: 0 });
  assert.notEqual(frame, null);
  assert.equal(frame!.seq, 1);
  assert.equal(frame!.samples.length, 800);
  assert.deepEqual(frame!.samples[0], { ch1: 0, ch2: 4095 });
  assert.deepEqual(frame!.samples[799], { ch1: 799, ch2: 0 });
  assert.ok(frame!.receivedAt > 0);
  assert.equal(assembler.pending, 0);
});

test('WaveformAssembler: 自定义帧长与 seq 递增', () => {
  const assembler = new WaveformAssembler(2);

  assert.equal(assembler.pushSample({ ch1: 1, ch2: 2 }), null);
  const first = assembler.pushSample({ ch1: 3, ch2: 4 });
  assert.equal(first!.seq, 1);
  assert.deepEqual(first!.samples, [
    { ch1: 1, ch2: 2 },
    { ch1: 3, ch2: 4 },
  ]);

  assert.equal(assembler.pushSample({ ch1: 5, ch2: 6 }), null);
  const second = assembler.pushSample({ ch1: 7, ch2: 8 });
  assert.equal(second!.seq, 2);
});

test('WaveformAssembler: reset 丢弃半帧但保持 seq 递增', () => {
  const assembler = new WaveformAssembler(1);

  const first = assembler.pushSample({ ch1: 1, ch2: 1 });
  assert.equal(first!.seq, 1);

  assembler.reset();
  assert.equal(assembler.pending, 0);

  const second = assembler.pushSample({ ch1: 2, ch2: 2 });
  assert.equal(second!.seq, 2);
});

test('WaveformAssembler: 非法帧长直接报错', () => {
  assert.throws(() => new WaveformAssembler(0), RangeError);
  assert.throws(() => new WaveformAssembler(1.5), RangeError);
});
