/**
 * 导入扫频 CSV（导出文件的回放入口）。
 *
 * 兼容两种表头：
 *   - 固件 uart_stream_send_sweep_csv() 的 5 列；
 *   - 上位机“扫频 CSV”导出的 7 列（末尾多 host_gain_db / host_cutoff_hz）。
 *
 * 前 5 列的名称与顺序必须一致，多余列忽略；数据行允许 BOM、CRLF、
 * 空行与字段两侧空格。中频增益和 -3 dB 截止频率始终由频点重新计算，
 * 不信任文件里可能过期的统计列。
 */

import { analyzeSweep } from '../analysis/sweep.ts';
import type { SweepPoint } from '../types.ts';

/** 上位机“扫频 CSV”导出时写入的表头。 */
export const SWEEP_EXPORT_HEADER =
  'freq_hz,input_vpp_mv,output_vpp_mv,gain_db,phase_deg,host_gain_db,host_cutoff_hz';

const REQUIRED_FIELDS = [
  'freq_hz',
  'input_vpp_mv',
  'output_vpp_mv',
  'gain_db',
  'phase_deg',
] as const;

const MAX_POINTS = 10000;

export type SweepCsvImport = {
  points: SweepPoint[];
  midGainDb: number;
  cutoffHz: number;
  /** 格式非法或数值越界而跳过的数据行数（不含空行）。 */
  ignoredRows: number;
};

export type SweepCsvImportResult =
  | { ok: true; data: SweepCsvImport }
  | { ok: false; error: string };

function headerFields(line: string): string[] {
  return line
    .replace(/^\uFEFF/u, '')
    .split(',')
    .map((field) => field.trim().toLowerCase());
}

/** 表头前 5 列是否为扫频字段；允许 6/7 列等扩展列。 */
export function isSweepFileHeader(line: string): boolean {
  const fields = headerFields(line);
  if (fields.length < REQUIRED_FIELDS.length) {
    return false;
  }
  return REQUIRED_FIELDS.every((name, index) => fields[index] === name);
}

function isFiniteNumber(value: number): boolean {
  return Number.isFinite(value);
}

function parsePoint(line: string): SweepPoint | null {
  const fields = line.split(',');
  if (fields.length < REQUIRED_FIELDS.length) {
    return null;
  }

  const values: number[] = [];
  for (let index = 0; index < REQUIRED_FIELDS.length; index += 1) {
    const text = fields[index]?.trim() ?? '';
    if (text.length === 0) {
      return null;
    }
    const value = Number(text);
    if (!isFiniteNumber(value)) {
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

  if (
    point.freqHz <= 0 ||
    point.inputVppMv < 0 ||
    point.outputVppMv < 0
  ) {
    return null;
  }

  return point;
}

/** 解析完整的扫频 CSV 文本；失败时返回可读的中文原因。 */
export function parseSweepCsvFile(text: string): SweepCsvImportResult {
  const lines = text.replace(/^\uFEFF/u, '').split(/\r?\n/u);

  let headerSeen = false;
  let ignoredRows = 0;
  const points: SweepPoint[] = [];

  for (const rawLine of lines) {
    const line = rawLine.trim();
    if (line.length === 0) {
      continue;
    }

    if (!headerSeen) {
      if (!isSweepFileHeader(line)) {
        return {
          ok: false,
          error:
            '缺少扫频 CSV 表头：需要 freq_hz,input_vpp_mv,output_vpp_mv,gain_db,phase_deg',
        };
      }
      headerSeen = true;
      continue;
    }

    if (points.length >= MAX_POINTS) {
      return {
        ok: false,
        error: `频点超过上限 ${MAX_POINTS} 个，疑似不是扫频 CSV`,
      };
    }

    const point = parsePoint(line);
    if (point === null) {
      ignoredRows += 1;
      continue;
    }
    points.push(point);
  }

  if (!headerSeen) {
    return { ok: false, error: '文件为空，没有找到扫频 CSV 表头' };
  }
  if (points.length === 0) {
    return { ok: false, error: '表头之后没有有效的扫频数据行' };
  }

  const analysis = analyzeSweep(points);
  return {
    ok: true,
    data: {
      points,
      midGainDb: analysis.midGainDb,
      cutoffHz: analysis.cutoffHz,
      ignoredRows,
    },
  };
}
