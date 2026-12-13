import type { Command, CommandResult, RoutingEvent } from '../src/core/index.ts';

export class CaptureTimeout extends Error {}

type Step = 'C' | 'R' | 'O';
const labels = { C: '波形', R: '输入电阻', O: '输出电阻' } as const;

/** 每次点击创建一个实例。命令确认只表示启动，必须等到本次数据到齐才可换档。 */
export class SingleCapture {
  #step: Step | null = null;
  #confirmed = false;
  #cancelled = false;
  #finish: ((error: string | CaptureTimeout) => void) | null = null;
  rinOhm = 0;
  routOhm = 0;

  cancel(): void {
    this.#cancelled = true;
    this.#finish?.('采集已中止');
  }

  receive(event: RoutingEvent): void {
    if (this.#step === null || !this.#finish) return;
    if (event.type === 'control' && event.message.kind === 'ok') {
      if (!event.message.command || event.message.command === this.#step) this.#confirmed = true;
      return;
    }
    if (!this.#confirmed) return;
    if (this.#step === 'C') {
      if (event.type === 'waveform') this.#finish('');
      return;
    }
    if (event.type !== 'control' || event.message.kind !== 'status') return;
    const status = event.message;
    const input = this.#step === 'R';
    if (status.mode !== (input ? 'RIN' : 'ROUT')) return;
    if (status.state === 'ERROR' || status.error !== 'NONE') {
      this.#finish(`${labels[this.#step]}测量失败（${status.error}）`);
    } else if (status.state === 'REPORT') {
      // 另一项可能仍是上次的缓存值，不能当作本次结果。
      if (input) this.rinOhm = status.rinOhm;
      else this.routOhm = status.routOhm;
      this.#finish((input ? this.rinOhm : this.routOhm) > 0 ? '' : `${labels[this.#step]}无有效结果`);
    }
  }

  async run(send: (command: Command) => Promise<CommandResult>, timeoutMs = 4000): Promise<void> {
    const tone = await send('K 1000 1023');
    if (this.#cancelled) return;
    // 兼容没有 K 命令、依靠外部信号源的老固件。
    if (!tone.ok && tone.error !== 'CMD' && tone.error !== 'ARG') {
      throw new Error(`激励设置失败（${tone.error}）`);
    }
    if (tone.ok) await new Promise<void>((resolve) => setTimeout(resolve, 10));
    for (const step of ['C', 'R', 'O'] as const) {
      if (this.#cancelled) return;
      this.#step = step;
      this.#confirmed = false;
      // ACK 和数据可能由同一次 USB 读取返回，监听必须先于发送。
      const completed = new Promise<string | CaptureTimeout>((resolve) => {
        this.#finish = (error) => {
          this.#finish = null;
          resolve(error);
        };
      });
      const timer = setTimeout(() => {
        this.#finish?.(new CaptureTimeout(`等待${labels[step]}超时`));
      }, timeoutMs);
      try {
        const ack = await send(step);
        if (this.#cancelled) return;
        if (!ack.ok) throw new Error(`${labels[step]}启动失败（${ack.error}）`);
        const error = await completed;
        if (this.#cancelled) return;
        if (error instanceof CaptureTimeout) throw error;
        if (error) throw new Error(error);
      } finally {
        clearTimeout(timer);
        this.#finish = null;
        this.#step = null;
      }
    }
  }
}
