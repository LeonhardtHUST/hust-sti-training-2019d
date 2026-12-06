import assert from 'node:assert/strict';
import { test } from 'node:test';

import { encodeCommand, parseControlLine } from '../src/core/index.ts';

test('encodeCommand: 每条命令一行', () => {
  assert.equal(encodeCommand('C'), 'C\n');
  assert.equal(encodeCommand('S'), 'S\n');
  assert.equal(encodeCommand('R'), 'R\n');
  assert.equal(encodeCommand('O'), 'O\n');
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

test('parseControlLine: @OK R / @OK O 电阻测量应答', () => {
  assert.deepEqual(parseControlLine('@OK R'), {
    kind: 'ok',
    command: 'R',
    raw: '@OK R',
  });
  assert.deepEqual(parseControlLine('@ok o'), {
    kind: 'ok',
    command: 'O',
    raw: '@ok o',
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
  assert.deepEqual(parseControlLine('@ERR RIN'), {
    kind: 'error',
    code: 'RIN',
    raw: '@ERR RIN',
  });
  assert.deepEqual(parseControlLine('@ERR ROUT'), {
    kind: 'error',
    code: 'ROUT',
    raw: '@ERR ROUT',
  });
  assert.deepEqual(parseControlLine('@ERR SIGNAL'), {
    kind: 'error',
    code: 'SIGNAL',
    raw: '@ERR SIGNAL',
  });
});

test('parseControlLine: @STATUS 固件 key=value 格式', () => {
  assert.deepEqual(
    parseControlLine(
      '@STATUS state=RUN,mode=SWEEP,points=12,target=61,cutoff_hz=3400,rin_ohm=0,rout_ohm=0',
    ),
    {
      kind: 'status',
      state: 'RUN',
      mode: 'SWEEP',
      points: 12,
      target: 61,
      cutoffHz: 3400,
      rinOhm: 0,
      routOhm: 0,
      error: 'NONE',
      raw: '@STATUS state=RUN,mode=SWEEP,points=12,target=61,cutoff_hz=3400,rin_ohm=0,rout_ohm=0',
    },
  );

  assert.deepEqual(
    parseControlLine(
      '@STATUS state=IDLE, mode=SWEEP, points=0, target=0, cutoff_hz=0, rin_ohm=0, rout_ohm=0',
    ),
    {
      kind: 'status',
      state: 'IDLE',
      mode: 'SWEEP',
      points: 0,
      target: 0,
      cutoffHz: 0,
      rinOhm: 0,
      routOhm: 0,
      error: 'NONE',
      raw: '@STATUS state=IDLE, mode=SWEEP, points=0, target=0, cutoff_hz=0, rin_ohm=0, rout_ohm=0',
    },
  );
});

test('parseControlLine: @STATUS 错误码 err=', () => {
  assert.deepEqual(
    parseControlLine(
      '@STATUS state=ERROR,mode=SWEEP,points=61,target=61,cutoff_hz=0,rin_ohm=0,rout_ohm=0,err=SIGNAL',
    ),
    {
      kind: 'status',
      state: 'ERROR',
      mode: 'SWEEP',
      points: 61,
      target: 61,
      cutoffHz: 0,
      rinOhm: 0,
      routOhm: 0,
      error: 'SIGNAL',
      raw: '@STATUS state=ERROR,mode=SWEEP,points=61,target=61,cutoff_hz=0,rin_ohm=0,rout_ohm=0,err=SIGNAL',
    },
  );
});

test('parseControlLine: @STATUS 电阻测量模式与数值', () => {
  assert.deepEqual(
    parseControlLine(
      '@STATUS state=REPORT,mode=RIN,points=0,target=0,cutoff_hz=0,rin_ohm=2060,rout_ohm=0',
    ),
    {
      kind: 'status',
      state: 'REPORT',
      mode: 'RIN',
      points: 0,
      target: 0,
      cutoffHz: 0,
      rinOhm: 2060,
      routOhm: 0,
      error: 'NONE',
      raw: '@STATUS state=REPORT,mode=RIN,points=0,target=0,cutoff_hz=0,rin_ohm=2060,rout_ohm=0',
    },
  );

  assert.deepEqual(
    parseControlLine(
      '@STATUS state=REPORT,mode=ROUT,points=0,target=0,cutoff_hz=0,rin_ohm=0,rout_ohm=2820',
    ),
    {
      kind: 'status',
      state: 'REPORT',
      mode: 'ROUT',
      points: 0,
      target: 0,
      cutoffHz: 0,
      rinOhm: 0,
      routOhm: 2820,
      error: 'NONE',
      raw: '@STATUS state=REPORT,mode=ROUT,points=0,target=0,cutoff_hz=0,rin_ohm=0,rout_ohm=2820',
    },
  );
});

test('parseControlLine: @STATUS 位置参数与缺省值', () => {
  assert.deepEqual(parseControlLine('@STATUS RUN 3 61 1234.5'), {
    kind: 'status',
    state: 'RUN',
    mode: 'UNKNOWN',
    points: 3,
    target: 61,
    cutoffHz: 1234.5,
    rinOhm: 0,
    routOhm: 0,
    error: 'NONE',
    raw: '@STATUS RUN 3 61 1234.5',
  });

  assert.deepEqual(parseControlLine('@STATUS'), {
    kind: 'status',
    state: 'UNKNOWN',
    mode: 'UNKNOWN',
    points: 0,
    target: 0,
    cutoffHz: 0,
    rinOhm: 0,
    routOhm: 0,
    error: 'NONE',
    raw: '@STATUS',
  });

  assert.deepEqual(parseControlLine('@STATUS state=IDLE'), {
    kind: 'status',
    state: 'IDLE',
    mode: 'UNKNOWN',
    points: 0,
    target: 0,
    cutoffHz: 0,
    rinOhm: 0,
    routOhm: 0,
    error: 'NONE',
    raw: '@STATUS state=IDLE',
  });

  assert.deepEqual(
    parseControlLine('@STATUS state=RIN,mode=,rin_ohm=-5,rout_ohm=abc'),
    {
      kind: 'status',
      state: 'RIN',
      mode: 'UNKNOWN',
      points: 0,
      target: 0,
      cutoffHz: 0,
      rinOhm: 0,
      routOhm: 0,
      error: 'NONE',
      raw: '@STATUS state=RIN,mode=,rin_ohm=-5,rout_ohm=abc',
    },
  );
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
