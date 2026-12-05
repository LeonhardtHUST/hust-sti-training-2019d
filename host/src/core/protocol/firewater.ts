/**
 * VOFA+ FireWater 文本协议（固件 uart_stream.c）的波形拼帧器。
 *
 * 固件每行发送 "ch1,ch2\n"，一帧固定 800 行。协议没有帧头，因此上位机
 * 只能按“收满 N 个合法采样行”切帧；拆行由 LineSplitter 负责，本类只接收
 * 已经通过 router 校验的 Sample。
 */

import { DEFAULT_SAMPLES_PER_FRAME } from '../../shared/config.ts';
import type { Sample, WaveformFrame } from '../types.ts';

export class WaveformAssembler {
  #samplesPerFrame: number;
  #samples: Sample[] = [];
  #seq = 0;

  constructor(samplesPerFrame: number = DEFAULT_SAMPLES_PER_FRAME) {
    if (!Number.isInteger(samplesPerFrame) || samplesPerFrame <= 0) {
      throw new RangeError('samplesPerFrame 必须是正整数');
    }
    this.#samplesPerFrame = samplesPerFrame;
  }

  /**
   * 追加一个采样点；收满一帧时返回该帧并把内部缓冲清空。
   * 帧序号跨 reset() 保持递增，便于 UI 区分“第几帧”。
   */
  pushSample(sample: Sample): WaveformFrame | null {
    // 复制一份，避免调用方之后复用同一个对象导致帧内容变化。
    this.#samples.push({ ch1: sample.ch1, ch2: sample.ch2 });

    if (this.#samples.length < this.#samplesPerFrame) {
      return null;
    }

    this.#seq += 1;
    const frame: WaveformFrame = {
      seq: this.#seq,
      receivedAt: Date.now(),
      samples: this.#samples,
    };
    this.#samples = [];
    return frame;
  }

  /** 丢弃未完成的半帧；不清零 seq。 */
  reset(): void {
    this.#samples = [];
  }

  /** 当前已缓存、尚未凑成一帧的点数。 */
  get pending(): number {
    return this.#samples.length;
  }
}
