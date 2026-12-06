import assert from 'node:assert/strict';
import { test } from 'node:test';

import {
  CommandQueue,
  type CommandResult,
  type CommandTransport,
} from '../src/core/index.ts';

class FakeTransport implements CommandTransport {
  written: string[] = [];

  async write(text: string): Promise<void> {
    this.written.push(text);
  }
}

function expectSuccess(result: CommandResult): Extract<CommandResult, { ok: true }> {
  if (!result.ok) {
    assert.fail(`期望成功，实际失败：${result.error}`);
  }
  return result;
}

function expectFailure(result: CommandResult): Extract<CommandResult, { ok: false }> {
  if (result.ok) {
    assert.fail('期望失败，实际成功');
  }
  return result;
}

test('CommandQueue: C 发送后由 @OK 消费', async () => {
  const transport = new FakeTransport();
  const queue = new CommandQueue(transport);

  const pending = queue.send('C');
  assert.deepEqual(transport.written, ['C\n']);
  assert.equal(queue.handleLine('@OK C'), true);

  const result = expectSuccess(await pending);
  assert.equal(result.command, 'C');
  assert.equal(result.message.kind, 'ok');
});

test('CommandQueue: R/O 发送后由对应 @OK 消费', async () => {
  const transport = new FakeTransport();
  const queue = new CommandQueue(transport);

  const rinPending = queue.send('R');
  assert.deepEqual(transport.written, ['R\n']);
  assert.equal(queue.handleLine('@OK O'), false);
  assert.equal(queue.handleLine('@OK R'), true);
  const rin = expectSuccess(await rinPending);
  assert.equal(rin.command, 'R');
  assert.equal(rin.message.kind, 'ok');

  const routPending = queue.send('O');
  assert.deepEqual(transport.written, ['R\n', 'O\n']);
  assert.equal(queue.handleLine('@OK O'), true);
  const rout = expectSuccess(await routPending);
  assert.equal(rout.command, 'O');
  assert.equal(rout.message.kind, 'ok');
});

test('CommandQueue: 电阻测量的 @ERR RIN/ROUT 转为失败', async () => {
  const transport = new FakeTransport();
  const queue = new CommandQueue(transport);

  const rinPending = queue.send('R');
  assert.equal(queue.handleLine('@ERR RIN'), true);
  const rin = expectFailure(await rinPending);
  assert.equal(rin.error, 'RIN');

  const routPending = queue.send('O');
  assert.equal(queue.handleLine('@ERR ROUT'), true);
  const rout = expectFailure(await routPending);
  assert.equal(rout.error, 'ROUT');
});

test('CommandQueue: ? 等待 @STATUS', async () => {
  const transport = new FakeTransport();
  const queue = new CommandQueue(transport);

  const pending = queue.send('?');
  assert.equal(
    queue.handleLine(
      '@STATUS state=RUN,mode=SWEEP,points=7,target=61,cutoff_hz=2500,rin_ohm=0,rout_ohm=0',
    ),
    true,
  );

  const result = expectSuccess(await pending);
  assert.equal(result.message.kind, 'status');
  if (result.message.kind === 'status') {
    assert.equal(result.message.state, 'RUN');
    assert.equal(result.message.mode, 'SWEEP');
    assert.equal(result.message.points, 7);
    assert.equal(result.message.target, 61);
    assert.equal(result.message.cutoffHz, 2500);
    assert.equal(result.message.rinOhm, 0);
    assert.equal(result.message.routOhm, 0);
    assert.equal(result.message.error, 'NONE');
  }
});

test('CommandQueue: ? 等待 @STATUS 并解析电阻字段', async () => {
  const transport = new FakeTransport();
  const queue = new CommandQueue(transport);

  const pending = queue.send('?');
  assert.equal(
    queue.handleLine(
      '@STATUS state=ERROR,mode=RIN,points=0,target=0,cutoff_hz=0,rin_ohm=2060,rout_ohm=2820,err=SIGNAL',
    ),
    true,
  );

  const result = expectSuccess(await pending);
  assert.equal(result.message.kind, 'status');
  if (result.message.kind === 'status') {
    assert.equal(result.message.state, 'ERROR');
    assert.equal(result.message.mode, 'RIN');
    assert.equal(result.message.rinOhm, 2060);
    assert.equal(result.message.routOhm, 2820);
    assert.equal(result.message.error, 'SIGNAL');
  }
});

test('CommandQueue: V 等待 @VERSION，@ERR 返回失败', async () => {
  const transport = new FakeTransport();
  const queue = new CommandQueue(transport);

  const versionPending = queue.send('V');
  assert.equal(queue.handleLine('@VERSION 2019d/1'), true);
  const version = expectSuccess(await versionPending);
  assert.equal(version.message.kind, 'version');

  const errorPending = queue.send('S');
  assert.equal(queue.handleLine('@ERR DDS'), true);
  const error = expectFailure(await errorPending);
  assert.equal(error.error, 'DDS');
  assert.equal(error.message?.kind, 'error');
});

test('CommandQueue: 不匹配的应答不消费', async () => {
  const transport = new FakeTransport();
  const queue = new CommandQueue(transport);

  const pending = queue.send('C');
  assert.equal(queue.handleLine('@VERSION 2019d/1'), false);
  assert.equal(queue.handleLine('@OK S'), false);
  assert.equal(queue.handleLine('not a control line'), false);
  assert.equal(queue.handleLine('@PING'), false);

  assert.equal(queue.handleLine('@OK C'), true);
  expectSuccess(await pending);
});

test('CommandQueue: W/D/T 带参数命令按首字母匹配 @OK', async () => {
  const transport = new FakeTransport();
  const queue = new CommandQueue(transport);

  const sweepPending = queue.send('W 100 100000 61 10');
  assert.deepEqual(transport.written, ['W 100 100000 61 10\n']);
  assert.equal(queue.handleLine('@OK C'), false);
  assert.equal(queue.handleLine('@OK W'), true);
  expectSuccess(await sweepPending);

  const dblPending = queue.send('D 450');
  assert.equal(queue.handleLine('@OK D'), true);
  expectSuccess(await dblPending);

  const testPending = queue.send('T 1');
  assert.equal(queue.handleLine('@OK T'), true);
  const test = expectSuccess(await testPending);
  assert.equal(test.command, 'T 1');
});

test('CommandQueue: @CLICK 不消费在途命令', async () => {
  const transport = new FakeTransport();
  const queue = new CommandQueue(transport);

  const pending = queue.send('?');
  assert.equal(
    queue.handleLine('@CLICK ms=320,thr=450,ok=1,n=2,first=0'),
    false,
  );
  assert.equal(queue.handleLine('@STATUS state=IDLE,test=1'), true);
  expectSuccess(await pending);
});

test('CommandQueue: 串行发送，前一条应答后才写下一行', async () => {
  const transport = new FakeTransport();
  const queue = new CommandQueue(transport);

  const first = queue.send('C');
  const second = queue.send('V');

  assert.deepEqual(transport.written, ['C\n']);
  assert.equal(queue.handleLine('@OK C'), true);
  await first;

  assert.deepEqual(transport.written, ['C\n', 'V\n']);
  assert.equal(queue.handleLine('@VERSION 2019d/1'), true);
  expectSuccess(await second);
});

test('CommandQueue: 超时返回 error，迟到应答不再消费', async () => {
  const transport = new FakeTransport();
  const queue = new CommandQueue(transport, { timeoutMs: 10 });

  const startedAt = Date.now();
  const result = expectFailure(await queue.send('A'));
  assert.match(result.error, /timeout after 10ms/u);
  assert.ok(Date.now() - startedAt >= 5);

  assert.deepEqual(transport.written, ['A\n']);
  assert.equal(queue.handleLine('@OK A'), false);

  const next = queue.send('C');
  assert.deepEqual(transport.written, ['A\n', 'C\n']);
  assert.equal(queue.handleLine('@OK C'), true);
  expectSuccess(await next);
});

test('CommandQueue: cancelAll 让在途和排队命令都失败', async () => {
  const transport = new FakeTransport();
  const queue = new CommandQueue(transport);

  const first = queue.send('C');
  const second = queue.send('S');
  assert.deepEqual(transport.written, ['C\n']);

  queue.cancelAll('USB 断开');

  const firstResult = expectFailure(await first);
  const secondResult = expectFailure(await second);
  assert.equal(firstResult.error, 'USB 断开');
  assert.equal(secondResult.error, 'USB 断开');
  assert.deepEqual(transport.written, ['C\n']);

  const next = queue.send('V');
  assert.deepEqual(transport.written, ['C\n', 'V\n']);
  queue.handleLine('@VERSION 2019d/1');
  expectSuccess(await next);
});

test('CommandQueue: 写入失败与同步抛错都转成 error', async () => {
  const rejecting: CommandTransport = {
    write(): Promise<void> {
      return Promise.reject(new Error('write failed'));
    },
  };
  const rejectedQueue = new CommandQueue(rejecting);
  const rejected = expectFailure(await rejectedQueue.send('C'));
  assert.equal(rejected.error, 'write failed');

  const throwing: CommandTransport = {
    write(): Promise<void> {
      throw new Error('boom');
    },
  };
  const thrownQueue = new CommandQueue(throwing);
  const thrown = expectFailure(await thrownQueue.send('S'));
  assert.equal(thrown.error, 'boom');
});
