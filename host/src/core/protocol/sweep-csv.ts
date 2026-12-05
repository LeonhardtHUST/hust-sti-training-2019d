/**
 * 扫频 CSV 解析与拼装。
 *
 * 固件 uart_stream_send_sweep_csv() 的格式：
 *
 *     freq_hz,input_vpp_mv,output_vpp_mv,gain_db,phase_deg
 *     100,1234,5678,13.25,45.0
 *     ...
 *
 * 表头固定 5 个字段；数据行按实际行数解析，不假设 61 点。
 */

import { analyzeSweep } from '../analysis/sweep.ts';
import type { SweepPoint, SweepResult } from '../types.ts';

export const SWEEP_CSV_HEADER = 'freq_hz,input_vpp_mv,output_vpp_mv,gain_db,phase_deg';

const HEADER_FIELDS = SWEEP_CSV_HEADER.split(',');
const SWEEP_FIELD_COUNT = HEADER_FIELDS.length;

/** 数值行是否满足固件声明的取值约束。 */
export function isValidSweepPoint(point: SweepPoint): boolean {
  return (
    Number.isFinite(point.freqHz) &&
    point.freqHz > 0 &&
    Number.isFinite(point.inputVppMv) &&
    point.inputVppMv >= 0 &&
    Number.isFinite(point.outputVppMv) &&
    point.outputVppMv >= 0 &&
    Number.isFinite(point.gainDb) &&
    Number.isFinite(point.phaseDeg)
  );
}

/**
 * 判断一行是否为扫频 CSV 表头。
 *
 * 容忍 BOM、字段两侧空格和大小写差异，字段顺序必须一致。
 */
export function isSweepHeader(line: string): boolean {
  const text = line.replace(/^\uFEFF/u, '');
  const fields = text.split(',').map((field) => field.trim().toLowerCase());

  return (
    fields.length === SWEEP_FIELD_COUNT &&
    fields.every((field, index) => field === HEADER_FIELDS[index])
  );
}

/** 解析一行 5 字段扫频数据；格式或数值非法时返回 null。 */
export function parseSweepPoint(line: string): SweepPoint | null {
  const fields = line.split(',');
  if (fields.length !== SWEEP_FIELD_COUNT) {
    return null;
  }

  const values: number[] = [];
  for (const field of fields) {
    const text = field.trim();
    if (text.length === 0) {
      return null;
    }
    const value = Number(text);
    if (!Number.isFinite(value)) {
      return null;
    }
    values.push(value);
  }

  const point: SweepPoint = {
    freqHz: values[0]!,
    inputVppMv: values[1]!,
    outputVppMv: values[2]!,
    gainDb: values[3]!,
    phaseDeg: values[4]!,
  };

  return isValidSweepPoint(point) ? point : null;
}

export class SweepAssembler {
  #points: SweepPoint[] = [];
  #seq = 0;

  /** 追加一个已校验的频点；非法点被静默忽略。 */
  pushPoint(point: SweepPoint): void {
    if (!isValidSweepPoint(point)) {
      return;
    }
    this.#points.push({ ...point });
  }

  /**
   * 结束并返回本次扫频结果；没有数据时返回 null。
   *
   * finish() 会清空内部缓冲（结果对象持有独立快照），因此重复调用返回
   * null。若只想放弃本次数据，调用 reset()。
   */
  finish(): SweepResult | null {
    if (this.#points.length === 0) {
      return null;
    }

    this.#seq += 1;
    const points = this.#points;
    this.#points = [];
    const { midGainDb, cutoffHz } = analyzeSweep(points);

    return {
      seq: this.#seq,
      receivedAt: Date.now(),
      points,
      midGainDb,
      cutoffHz,
    };
  }

  /** 丢弃尚未结束的扫频数据；不清零 seq。 */
  reset(): void {
    this.#points = [];
  }

  get count(): number {
    return this.#points.length;
  }
}
