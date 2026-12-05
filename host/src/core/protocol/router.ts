/**
 * 把 USB CDC 的一行文本分流成协议事件。
 *
 * 优先级与 docs/HOST-PROTOCOL.md 一致：
 *   1. `@` 开头 -> 控制应答；
 *   2. 扫频 CSV 表头 -> sweep-header；
 *   3. 2 个 0..4095 十进制整数 -> 波形 sample（收满 N 个产生 waveform）；
 *   4. 5 个合法数值 -> 扫频 sweep-point；
 *   5. 其它 -> ignored。
 *
 * 扫频结束不在这里用定时器判断：UI 在最后一个 sweep-point 之后空闲
 * DEFAULT_SWEEP_IDLE_MS 再调用 finishSweep()。收到新表头或 2 字段波形行时
 * 说明扫频数据已经断开，本类会先补一个 sweep-end。
 *
 * 协议没有帧头；收到控制行、表头或非法行会丢弃未完成的半帧。
 */

import { DEFAULT_SAMPLES_PER_FRAME } from '../../shared/config.ts';
import type { ControlMessage, RoutingEvent, Sample } from '../types.ts';
import { parseControlLine } from './commands.ts';
import { WaveformAssembler } from './firewater.ts';
import { isSweepHeader, parseSweepPoint, SweepAssembler } from './sweep-csv.ts';

export type ProtocolRouterOptions = {
  samplesPerFrame?: number;
};

const ADC_CODE_MAX = 4095;

/** 严格按固件的十进制整数格式校验 ADC 码值。 */
function parseAdcCode(text: string): number | null {
  const value = text.trim();
  if (!/^\d+$/u.test(value)) {
    return null;
  }
  const code = Number(value);
  if (!Number.isInteger(code) || code < 0 || code > ADC_CODE_MAX) {
    return null;
  }
  return code;
}

function parseSampleLine(fields: string[]): Sample | null {
  const ch1 = parseAdcCode(fields[0]!);
  const ch2 = parseAdcCode(fields[1]!);
  if (ch1 === null || ch2 === null) {
    return null;
  }
  return { ch1, ch2 };
}

export class ProtocolRouter {
  #waveform: WaveformAssembler;
  #sweep: SweepAssembler;

  constructor(options: ProtocolRouterOptions = {}) {
    this.#waveform = new WaveformAssembler(
      options.samplesPerFrame ?? DEFAULT_SAMPLES_PER_FRAME,
    );
    this.#sweep = new SweepAssembler();
  }

  /** 处理一条完整行（不带换行）；空行返回空数组。 */
  pushLine(line: string): RoutingEvent[] {
    const text = line.trim();
    if (text.length === 0) {
      return [];
    }

    if (text.startsWith('@')) {
      // 控制行可以出现在两帧之间；它不参与波形计数，也不结束扫频
      // （扫频是否结束由 UI 的空闲计时器判断）。
      this.#waveform.reset();
      const message: ControlMessage = parseControlLine(text);
      return [{ type: 'control', message }];
    }

    if (isSweepHeader(text)) {
      const events: RoutingEvent[] = [];
      this.#finishSweepInto(events);
      this.#waveform.reset();
      events.push({ type: 'sweep-header' });
      return events;
    }

    const fields = text.split(',');

    if (fields.length === 2) {
      const sample = parseSampleLine(fields);
      if (sample === null) {
        this.#waveform.reset();
        return [{ type: 'ignored', line }];
      }

      const events: RoutingEvent[] = [];
      // 2 字段波形行表示扫频数据已经结束。
      this.#finishSweepInto(events);
      events.push({ type: 'sample', sample });

      const frame = this.#waveform.pushSample(sample);
      if (frame !== null) {
        events.push({ type: 'waveform', frame });
      }
      return events;
    }

    if (fields.length === 5) {
      const point = parseSweepPoint(text);
      if (point === null) {
        this.#waveform.reset();
        return [{ type: 'ignored', line }];
      }

      // 5 字段数据行只可能来自扫频；若没有先收到表头，也接受并从当前点
      // 开始累计，同时丢弃可能残留的半帧波形。
      this.#waveform.reset();
      this.#sweep.pushPoint(point);
      return [{ type: 'sweep-point', point }];
    }

    this.#waveform.reset();
    return [{ type: 'ignored', line }];
  }

  /**
   * 由 UI 在扫频空闲 DEFAULT_SWEEP_IDLE_MS 后调用，结束当前扫频。
   * 没有未完成数据时返回 null。
   */
  finishSweep(): RoutingEvent | null {
    const result = this.#sweep.finish();
    return result === null ? null : { type: 'sweep-end', result };
  }

  /** USB 断开 / 页面重置时清空半帧、半次扫频和行内状态。 */
  reset(): void {
    this.#waveform.reset();
    this.#sweep.reset();
  }

  #finishSweepInto(events: RoutingEvent[]): void {
    const result = this.#sweep.finish();
    if (result !== null) {
      events.push({ type: 'sweep-end', result });
    }
  }
}
