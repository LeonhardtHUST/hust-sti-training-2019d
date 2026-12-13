import assert from 'node:assert/strict';
import { test } from 'node:test';
import { CommandQueue, ProtocolRouter } from '../src/core/index.ts';
import type { Command } from '../src/core/index.ts';
import { SingleCapture } from '../web/capture.ts';
import { DemoDevice, DEMO_BASELINE } from '../web/demo.ts';

function fixture(samplesPerFrame = 2) {
  const commands: string[] = [];
  const capture = new SingleCapture();
  const router = new ProtocolRouter({ samplesPerFrame });
  let write: (command: string) => void = () => {};
  const queue = new CommandQueue({
    write: async (line) => {
      commands.push(line.trim());
      write(line.trim());
    },
  });
  function emit(line: string) {
    queue.handleLine(line);
    for (const event of router.pushLine(line)) capture.receive(event);
  }
  const send = (command: Command) => queue.send(command);
  return { capture, commands, emit, send, onCommand: (fn: typeof write) => { write = fn; } };
}

test('单次采集通过与实板相同的协议收齐波形和两项电阻', async () => {
  const f = fixture(800);
  const demo = new DemoDevice({ timeScale: 0.03, emit: f.emit });
  f.onCommand((command) => demo.write(command + '\n'));
  try {
    await f.capture.run(f.send);
    assert.deepEqual(f.commands, ['K 1000 1023', 'C', 'R', 'O']);
    assert.equal(f.capture.rinOhm, DEMO_BASELINE.rinOhm);
    assert.equal(f.capture.routOhm, DEMO_BASELINE.routOhm);
  } finally {
    demo.dispose();
  }
});

test('同一 USB 包含确认和数据时按模式等 REPORT，忽略缓存值', async () => {
  const f = fixture();
  f.onCommand((command) => {
    if (command.startsWith('K ')) return f.emit('@ERR CMD');
    f.emit('@OK ' + command);
    if (command === 'C') {
      f.emit('500,600');
      f.emit('501,601');
    } else if (command === 'R') {
      f.emit('@STATUS state=REPORT,mode=ROUT,rout_ohm=222');
      f.emit('@STATUS state=ACQUIRE,mode=RIN,rin_ohm=111');
      assert.equal(f.capture.rinOhm, 0);
      f.emit('@STATUS state=REPORT,mode=RIN,rin_ohm=2010,rout_ohm=222');
    } else {
      assert.equal(f.capture.routOhm, 0);
      f.emit('@STATUS state=REPORT,mode=ROUT,rout_ohm=3000');
    }
  });
  await f.capture.run(f.send);
  assert.equal(f.capture.rinOhm, 2010);
  assert.equal(f.capture.routOhm, 3000);
});

test('电阻采样错误中止组合，不重复发送或保留旧值', async () => {
  const f = fixture();
  f.onCommand((command) => {
    f.emit('@OK ' + command[0]);
    if (command === 'C') {
      f.emit('500,600');
      f.emit('501,601');
    } else if (command === 'R') {
      f.emit('@STATUS state=ERROR,mode=RIN,err=SIGNAL,rout_ohm=222');
    }
  });
  await assert.rejects(f.capture.run(f.send), /输入电阻.*SIGNAL/u);
  assert.deepEqual(f.commands, ['K 1000 1023', 'C', 'R']);
  assert.equal(f.capture.routOhm, 0);
});

test('丢帧超时、用户中止均不切换到电阻测量', async () => {
  for (const cancel of [false, true]) {
    const f = fixture();
    f.onCommand((command) => {
      f.emit('@OK ' + command[0]);
      if (command === 'C' && cancel) queueMicrotask(() => f.capture.cancel());
    });
    const run = f.capture.run(f.send, 30);
    if (cancel) await run;
    else await assert.rejects(run, /波形超时/u);
    assert.deepEqual(f.commands, ['K 1000 1023', 'C']);
  }
});
