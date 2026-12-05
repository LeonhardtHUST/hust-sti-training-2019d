import assert from 'node:assert/strict';
import { test } from 'node:test';

import { encodeCommand, parseControlLine } from '../src/core/index.ts';

test('encodeCommand: 每条命令一行', () => {
  assert.equal(encodeCommand('C'), 'C\n');
  assert.equal(encodeCommand('S'), 'S\n');
  assert.equal(encodeCommand('A'), 'A\n');
  assert.equal(encodeCommand('?'), '?\n');
  assert.equal(encodeCommand('V'), 'V\n');
});

test('parseControlLine: @OK', () => {
  assert.deepEqual(parseControlLine('@OK C'), {
    kind: 'ok',
    command: 'C',
    raw: '@OK C',
  });
  assert.deepEqual(parseControlLine('@ok c'), {
    kind: 'ok',
    command: 'C',
    raw: '@ok c',
  });
  assert.deepEqual(parseControlLine('  @OK  '), {
    kind: 'ok',
    command: '',
    raw: '@OK',
  });
});

test('parseControlLine: @ERR', () => {
  assert.deepEqual(parseControlLine('@ERR BUSY'), {
    kind: 'error',
    code: 'BUSY',
    raw: '@ERR BUSY',
  });
  assert.deepEqual(parseControlLine('@ERR'), {
    kind: 'error',
    code: 'ERROR',
    raw: '@ERR',
  });
});

test('parseControlLine: @STATUS 固件 key=value 格式', () => {
  assert.deepEqual(
    parseControlLine('@STATUS state=RUN,points=12,target=61,cutoff_hz=3400'),
    {
      kind: 'status',
      state: 'RUN',
      points: 12,
      target: 61,
      cutoffHz: 3400,
      raw: '@STATUS state=RUN,points=12,target=61,cutoff_hz=3400',
    },
  );

  assert.deepEqual(
    parseControlLine('@STATUS state=IDLE, points=0, target=0, cutoff_hz=0'),
    {
      kind: 'status',
      state: 'IDLE',
      points: 0,
      target: 0,
      cutoffHz: 0,
      raw: '@STATUS state=IDLE, points=0, target=0, cutoff_hz=0',
    },
  );
});

test('parseControlLine: @STATUS 位置参数与缺省值', () => {
  assert.deepEqual(parseControlLine('@STATUS RUN 3 61 1234.5'), {
    kind: 'status',
    state: 'RUN',
    points: 3,
    target: 61,
    cutoffHz: 1234.5,
    raw: '@STATUS RUN 3 61 1234.5',
  });

  assert.deepEqual(parseControlLine('@STATUS'), {
    kind: 'status',
    state: 'UNKNOWN',
    points: 0,
    target: 0,
    cutoffHz: 0,
    raw: '@STATUS',
  });
});

test('parseControlLine: @VERSION 与 unknown', () => {
  assert.deepEqual(parseControlLine('@VERSION 2019d/1'), {
    kind: 'version',
    version: '2019d/1',
    raw: '@VERSION 2019d/1',
  });

  assert.deepEqual(parseControlLine('@PING'), {
    kind: 'unknown',
    raw: '@PING',
  });
  assert.deepEqual(parseControlLine('plain text'), {
    kind: 'unknown',
    raw: 'plain text',
  });
  assert.deepEqual(parseControlLine('@'), {
    kind: 'unknown',
    raw: '@',
  });
});
