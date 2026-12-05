import assert from 'node:assert/strict';
import { test } from 'node:test';

import { LineSplitter } from '../src/core/index.ts';

test('LineSplitter: 跨 chunk 拼行并兼容 CRLF', () => {
  const splitter = new LineSplitter();

  assert.deepEqual(splitter.push('1,2\r'), []);
  assert.deepEqual(splitter.push('\n3,4\n\n5,6\n'), ['1,2', '3,4', '5,6']);
});

test('LineSplitter: 没有换行的尾部留到下一次 push', () => {
  const splitter = new LineSplitter();

  assert.deepEqual(splitter.push('abc'), []);
  assert.deepEqual(splitter.push('def'), []);
  assert.deepEqual(splitter.push('\n'), ['abcdef']);
});

test('LineSplitter: 空 chunk 与纯空白行不产生输出', () => {
  const splitter = new LineSplitter();

  assert.deepEqual(splitter.push(''), []);
  assert.deepEqual(splitter.push('   \n\t\n@OK C\n'), ['@OK C']);
});

test('LineSplitter: reset 丢弃半行', () => {
  const splitter = new LineSplitter();

  assert.deepEqual(splitter.push('half'), []);
  splitter.reset();
  assert.deepEqual(splitter.push('line\n'), ['line']);
});
