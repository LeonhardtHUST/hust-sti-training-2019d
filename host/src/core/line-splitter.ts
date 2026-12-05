/**
 * 把 Web Serial 任意分块到达的文本拼接成完整行。
 *
 * - 兼容 `\n` 与 `\r\n`（行尾 `\r` 会被去掉）；
 * - 空行和纯空白行直接丢弃；
 * - 最后一段没有换行的数据留在缓冲区，等下一次 push()；
 * - reset() 用于 USB 断开时丢弃半行。
 */
export class LineSplitter {
  #buffer = '';

  push(chunk: string): string[] {
    if (chunk.length === 0) {
      return [];
    }

    this.#buffer += chunk;
    const lines: string[] = [];

    for (;;) {
      const newline = this.#buffer.indexOf('\n');
      if (newline < 0) {
        break;
      }

      let line = this.#buffer.slice(0, newline);
      this.#buffer = this.#buffer.slice(newline + 1);

      if (line.endsWith('\r')) {
        line = line.slice(0, -1);
      }
      if (line.trim().length > 0) {
        lines.push(line);
      }
    }

    return lines;
  }

  reset(): void {
    this.#buffer = '';
  }
}
