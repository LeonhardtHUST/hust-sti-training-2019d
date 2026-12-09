import assert from 'node:assert/strict';
import { test } from 'node:test';

import { encodeCommand, parseControlLine } from '../src/core/index.ts';

/** 老固件 @STATUS 没有的扩展字段默认值。 */
const STATUS_COMPAT = {
  fMinHz: 0,
  fMaxHz: 0,
  configPoints: 0,
  settleMs: 0,
  doubleClickMs: 0,
  clickTest: false,
  continuous: false,
};

test('encodeCommand: 每条命令一行', () => {
  assert.equal(encodeCommand('C'), 'C\n');
  assert.equal(encodeCommand('S'), 'S\n');
  assert.equal(encodeCommand('L'), 'L\n');
  assert.equal(encodeCommand('R'), 'R\n');
  assert.equal(encodeCommand('O'), 'O\n');
  assert.equal(encodeCommand('A'), 'A\n');
  assert.equal(encodeCommand('F'), 'F\n');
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
      ...STATUS_COMPAT,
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
      ...STATUS_COMPAT,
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
      ...STATUS_COMPAT,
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
      ...STATUS_COMPAT,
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
      ...STATUS_COMPAT,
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
    ...STATUS_COMPAT,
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
    ...STATUS_COMPAT,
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
    ...STATUS_COMPAT,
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
      ...STATUS_COMPAT,
      raw: '@STATUS state=RIN,mode=,rin_ohm=-5,rout_ohm=abc',
    },
  );
});

test('encodeCommand: 带参数命令', () => {
  assert.equal(encodeCommand('W 100 100000 61 10'), 'W 100 100000 61 10\n');
  assert.equal(encodeCommand('D 450'), 'D 450\n');
  assert.equal(encodeCommand('T 1'), 'T 1\n');
  assert.equal(encodeCommand('T 0'), 'T 0\n');
});

test('parseControlLine: @STATUS 扩展字段（扫频配置 / 双击 / 测试）', () => {
  assert.deepEqual(
    parseControlLine(
      '@STATUS state=IDLE,mode=SWEEP,points=0,target=0,cutoff_hz=0,rin_ohm=0,rout_ohm=0,err=NONE,fmin=100,fmax=100000,cfgpts=61,settle=10,dbl=450,test=1',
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
      fMinHz: 100,
      fMaxHz: 100000,
      configPoints: 61,
      settleMs: 10,
      doubleClickMs: 450,
      clickTest: true,
      continuous: false,
      raw: '@STATUS state=IDLE,mode=SWEEP,points=0,target=0,cutoff_hz=0,rin_ohm=0,rout_ohm=0,err=NONE,fmin=100,fmax=100000,cfgpts=61,settle=10,dbl=450,test=1',
    },
  );
});

test('parseControlLine: @STATUS loop=1 持续扫频', () => {
  assert.deepEqual(
    parseControlLine(
      '@STATUS state=RUN,mode=SWEEP,points=12,target=61,cutoff_hz=0,rin_ohm=0,rout_ohm=0,err=NONE,fmin=100,fmax=100000,cfgpts=61,settle=10,dbl=450,test=0,loop=1',
    ),
    {
      kind: 'status',
      state: 'RUN',
      mode: 'SWEEP',
      points: 12,
      target: 61,
      cutoffHz: 0,
      rinOhm: 0,
      routOhm: 0,
      error: 'NONE',
      fMinHz: 100,
      fMaxHz: 100000,
      configPoints: 61,
      settleMs: 10,
      doubleClickMs: 450,
      clickTest: false,
      continuous: true,
      raw: '@STATUS state=RUN,mode=SWEEP,points=12,target=61,cutoff_hz=0,rin_ohm=0,rout_ohm=0,err=NONE,fmin=100,fmax=100000,cfgpts=61,settle=10,dbl=450,test=0,loop=1',
    },
  );
});

test('parseControlLine: @STATUS 扩展字段非法值时归零', () => {
  assert.deepEqual(
    parseControlLine(
      '@STATUS state=IDLE,fmin=abc,fmax=-1,cfgpts=x,settle=,dbl=abc,test=',
    ),
    {
      kind: 'status',
      state: 'IDLE',
      mode: 'UNKNOWN',
      points: 0,
      target: 0,
      cutoffHz: 0,
      rinOhm: 0,
      routOhm: 0,
      error: 'NONE',
      fMinHz: 0,
      fMaxHz: 0,
      configPoints: 0,
      settleMs: 0,
      doubleClickMs: 0,
      clickTest: false,
      continuous: false,
      raw: '@STATUS state=IDLE,fmin=abc,fmax=-1,cfgpts=x,settle=,dbl=abc,test=',
    },
  );
});

test('parseControlLine: @CLICK 按键测试事件', () => {
  assert.deepEqual(parseControlLine('@CLICK ms=320,thr=450,ok=1,n=2,first=0'), {
    kind: 'click',
    intervalMs: 320,
    thresholdMs: 450,
    pass: true,
    count: 2,
    first: false,
    raw: '@CLICK ms=320,thr=450,ok=1,n=2,first=0',
  });

  assert.deepEqual(parseControlLine('@CLICK ms=0,thr=450,ok=0,n=1,first=1'), {
    kind: 'click',
    intervalMs: 0,
    thresholdMs: 450,
    pass: false,
    count: 1,
    first: true,
    raw: '@CLICK ms=0,thr=450,ok=0,n=1,first=1',
  });

  assert.deepEqual(parseControlLine('@CLICK'), {
    kind: 'click',
    intervalMs: 0,
    thresholdMs: 0,
    pass: false,
    count: 0,
    first: false,
    raw: '@CLICK',
  });
});

test('parseControlLine: @FAULT 故障诊断结果', () => {
  assert.deepEqual(
    parseControlLine(
      '@FAULT code=R1_OPEN,conf=92,alt=R4_OPEN,altconf=89,flags=0,rin=15000,rout=2000,mid=-5188,shape=5869,hf=-2407,fl=0,fh=0',
    ),
    {
      kind: 'fault',
      code: 'R1_OPEN',
      confidence: 92,
      runnerUp: 'R4_OPEN',
      runnerUpConfidence: 89,
      flags: 0,
      rinOhm: 15000,
      routOhm: 2000,
      gainMidDb: -51.88,
      lowShapeDb: 58.69,
      hfDroopDb: -24.07,
      fLowHz: 0,
      fHighHz: 0,
      raw: '@FAULT code=R1_OPEN,conf=92,alt=R4_OPEN,altconf=89,flags=0,rin=15000,rout=2000,mid=-5188,shape=5869,hf=-2407,fl=0,fh=0',
    },
  );

  const minimal = parseControlLine('@fault code=c2_double');
  assert.equal(minimal.kind, 'fault');
  if (minimal.kind === 'fault') {
    assert.equal(minimal.code, 'C2_DOUBLE');
    assert.equal(minimal.confidence, 0);
    assert.equal(minimal.runnerUp, 'UNKNOWN');
    assert.equal(minimal.flags, 0);
    assert.equal(minimal.gainMidDb, 0);
  }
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
