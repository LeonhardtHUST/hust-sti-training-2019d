/**
 * 导入上位机“会话 JSON”。
 *
 * 会话文件把一次页面的波形帧、扫频点、R/O、固件版本和换算参数打包在
 * 一起。解析器不信任文件内容：所有数值重新校验，扫频统计量重新计算，
 * 波形电压按会话里的 VREF / 前端系数重新换算。
 *
 * 旧文件或手工裁剪过的文件可以只有 waveform 或只有 sweep；两段都没有
 * 时返回错误。无法识别的字段一律忽略，格式问题通过 warnings 报告。
 */

import { analyzeSweep } from '../analysis/sweep.ts';
import { isValidSweepPoint } from '../protocol/sweep-csv.ts';
import { validateSweepConfig } from '../sweep-config.ts';
import type { SweepConfig } from '../sweep-config.ts';
import type { AnalysisConfig } from '../analysis/waveform.ts';
import type { WaveformAnalysis } from '../analysis/waveform.ts';
import type {
  Sample,
  SweepPoint,
  SweepResult,
  WaveformFrame,
} from '../types.ts';

/** 上位机导出会话 JSON 的稳定形状。 */
export type SessionSnapshot = {
  source?: string;
  exportedAt: string;
  demo: boolean;
  protocol: string;
  config: {
    vref: number;
    frontendScale: number;
    fullScale: number;
    samplesPerPeriod: number;
    samplesPerFrame: number;
    sweep: SweepConfig;
    doubleClickMs: number;
  };
  firmwareVersion: string;
  deviceState: string;
  resistance: {
    rinOhm: number;
    routOhm: number;
  };
  counters: {
    sampleLines: number;
    waveformFrames: number;
    sweepPoints: number;
  };
  waveform:
    | null
    | {
        seq: number;
        receivedAt: number;
        samples: Sample[];
        analysis: WaveformAnalysis | null;
      };
  sweep:
    | null
    | {
        points: SweepPoint[];
        midGainDb: number;
        cutoffHz: number;
        receivedAt?: number;
        complete: boolean;
      };
};

export type ImportedSession = {
  exportedAt: string | null;
  demo: boolean;
  protocol: string;
  firmwareVersion: string;
  deviceState: string;
  resistance: {
    rinOhm: number;
    routOhm: number;
  };
  /** 会话记录的电压换算参数；缺失或非法时为 null。 */
  config: AnalysisConfig | null;
  samplesPerFrame: number | null;
  sweepConfig: SweepConfig | null;
  doubleClickMs: number | null;
  waveform: WaveformFrame | null;
  sweep: (SweepResult & { complete?: boolean }) | null;
  warnings: string[];
};

export type SessionImportResult =
  | { ok: true; session: ImportedSession }
  | { ok: false; error: string };

const MAX_WAVEFORM_SAMPLES = 200000;
const MAX_SWEEP_POINTS = 10000;

type JsonRecord = Record<string, unknown>;

function asRecord(value: unknown): JsonRecord | null {
  if (typeof value !== 'object' || value === null || Array.isArray(value)) {
    return null;
  }
  return value as JsonRecord;
}

function asFiniteNumber(value: unknown): number | null {
  return typeof value === 'number' && Number.isFinite(value) ? value : null;
}

function asPositiveNumber(value: unknown): number | null {
  const parsed = asFiniteNumber(value);
  return parsed !== null && parsed > 0 ? parsed : null;
}

function asString(value: unknown): string | null {
  return typeof value === 'string' ? value : null;
}

function parseAnalysisConfig(
  raw: unknown,
  warnings: string[],
): AnalysisConfig | null {
  const record = asRecord(raw);
  if (record === null) {
    return null;
  }

  const vref = asPositiveNumber(record.vref);
  const frontendScale = asPositiveNumber(record.frontendScale);
  if (vref === null || frontendScale === null) {
    warnings.push('会话缺少合法的 VREF / 前端系数，波形按当前界面参数换算');
    return null;
  }

  const config: AnalysisConfig = { vref, frontendScale };

  const fullScale = asPositiveNumber(record.fullScale);
  if (fullScale !== null) {
    config.fullScale = fullScale;
  }

  const samplesPerPeriod = asFiniteNumber(record.samplesPerPeriod);
  if (
    samplesPerPeriod !== null &&
    Number.isInteger(samplesPerPeriod) &&
    samplesPerPeriod >= 4
  ) {
    config.samplesPerPeriod = samplesPerPeriod;
  }

  return config;
}

function parseSweepConfig(
  raw: unknown,
  warnings: string[],
): SweepConfig | null {
  const record = asRecord(raw);
  if (record === null) {
    return null;
  }

  const fMinHz = asPositiveNumber(record.fMinHz);
  const fMaxHz = asPositiveNumber(record.fMaxHz);
  const points = asFiniteNumber(record.points);
  const settleMs = asFiniteNumber(record.settleMs);

  if (
    fMinHz === null ||
    fMaxHz === null ||
    points === null ||
    settleMs === null ||
    !Number.isInteger(points)
  ) {
    warnings.push('会话里的扫频参数不完整，保留当前表单值');
    return null;
  }

  const config: SweepConfig = { fMinHz, fMaxHz, points, settleMs };
  const error = validateSweepConfig(config);
  if (error !== null) {
    warnings.push(`会话里的扫频参数非法（${error}），保留当前表单值`);
    return null;
  }
  return config;
}

function parseWaveform(
  raw: unknown,
  now: number,
  warnings: string[],
): WaveformFrame | null {
  if (raw === null || raw === undefined) {
    return null;
  }

  const record = asRecord(raw);
  if (record === null) {
    warnings.push('波形字段不是对象，已忽略');
    return null;
  }

  const rawSamples = record.samples;
  if (!Array.isArray(rawSamples) || rawSamples.length === 0) {
    warnings.push('波形缺少 samples，已忽略');
    return null;
  }
  if (rawSamples.length > MAX_WAVEFORM_SAMPLES) {
    warnings.push(
      `波形点数 ${rawSamples.length} 超过上限 ${MAX_WAVEFORM_SAMPLES}，已忽略`,
    );
    return null;
  }

  const samples: Sample[] = [];
  for (const item of rawSamples) {
    const sample = asRecord(item);
    const ch1 = sample === null ? null : asFiniteNumber(sample.ch1);
    const ch2 = sample === null ? null : asFiniteNumber(sample.ch2);
    if (ch1 === null || ch2 === null) {
      warnings.push('波形样本格式非法，已忽略整帧');
      return null;
    }
    samples.push({ ch1, ch2 });
  }

  const seq = asFiniteNumber(record.seq);
  const receivedAt = asFiniteNumber(record.receivedAt);

  return {
    seq: seq !== null ? Math.trunc(seq) : 0,
    receivedAt:
      receivedAt !== null && receivedAt > 0 ? Math.trunc(receivedAt) : now,
    samples,
  };
}

function parseSweepPoint(value: unknown): SweepPoint | null {
  const record = asRecord(value);
  if (record === null) {
    return null;
  }

  const freqHz = asFiniteNumber(record.freqHz);
  const inputVppMv = asFiniteNumber(record.inputVppMv);
  const outputVppMv = asFiniteNumber(record.outputVppMv);
  const gainDb = asFiniteNumber(record.gainDb);
  const phaseDeg = asFiniteNumber(record.phaseDeg);

  if (
    freqHz === null ||
    inputVppMv === null ||
    outputVppMv === null ||
    gainDb === null ||
    phaseDeg === null
  ) {
    return null;
  }

  const point: SweepPoint = {
    freqHz,
    inputVppMv,
    outputVppMv,
    gainDb,
    phaseDeg,
  };
  return isValidSweepPoint(point) ? point : null;
}

function parseSweep(
  raw: unknown,
  receivedAt: number,
  warnings: string[],
): ImportedSession['sweep'] {
  if (raw === null || raw === undefined) {
    return null;
  }

  const record = asRecord(raw);
  if (record === null) {
    warnings.push('扫频字段不是对象，已忽略');
    return null;
  }

  const rawPoints = record.points;
  if (!Array.isArray(rawPoints) || rawPoints.length === 0) {
    warnings.push('扫频缺少 points，已忽略');
    return null;
  }
  if (rawPoints.length > MAX_SWEEP_POINTS) {
    warnings.push(
      `扫频频点数 ${rawPoints.length} 超过上限 ${MAX_SWEEP_POINTS}，已忽略`,
    );
    return null;
  }

  const points: SweepPoint[] = [];
  let ignored = 0;
  for (const item of rawPoints) {
    const point = parseSweepPoint(item);
    if (point === null) {
      ignored += 1;
      continue;
    }
    points.push(point);
  }

  if (ignored > 0) {
    warnings.push(`扫频有 ${ignored} 个频点非法，已跳过`);
  }
  if (points.length === 0) {
    warnings.push('扫频没有有效频点，已忽略');
    return null;
  }

  const analysis = analyzeSweep(points);
  return {
    seq: 0,
    receivedAt: asFiniteNumber(record.receivedAt) ?? receivedAt,
    complete: record.complete !== false && ignored === 0,
    points,
    midGainDb: analysis.midGainDb,
    cutoffHz: analysis.cutoffHz,
  };
}

function parseResistance(
  raw: unknown,
  warnings: string[],
): { rinOhm: number; routOhm: number } {
  const record = asRecord(raw);
  if (record === null) {
    return { rinOhm: 0, routOhm: 0 };
  }

  const rin = asFiniteNumber(record.rinOhm);
  const rout = asFiniteNumber(record.routOhm);
  if (
    (rin !== null && rin < 0) ||
    (rout !== null && rout < 0)
  ) {
    warnings.push('会话里的 RIN / ROUT 为负数，按未测量处理');
  }

  return {
    rinOhm: rin !== null && rin >= 0 ? rin : 0,
    routOhm: rout !== null && rout >= 0 ? rout : 0,
  };
}

/** 解析会话 JSON 文本；失败时返回可读的中文原因。 */
export function parseSessionFile(
  text: string,
  now = Date.now(),
): SessionImportResult {
  let root: unknown;
  try {
    root = JSON.parse(text);
  } catch (error) {
    const reason = error instanceof Error ? error.message : String(error);
    return { ok: false, error: `不是合法的 JSON：${reason}` };
  }

  const record = asRecord(root);
  if (record === null) {
    return { ok: false, error: '会话文件顶层必须是 JSON 对象' };
  }

  const warnings: string[] = [];
  const exportedAt = asString(record.exportedAt);
  const exportedAtMs =
    exportedAt === null ? Number.NaN : Date.parse(exportedAt);
  const receivedAt = Number.isFinite(exportedAtMs) ? exportedAtMs : now;

  const configRecord = asRecord(record.config);
  const config = parseAnalysisConfig(configRecord, warnings);
  const sweepConfig =
    configRecord === null
      ? null
      : parseSweepConfig(configRecord.sweep, warnings);

  const rawSamplesPerFrame =
    configRecord === null ? null : asFiniteNumber(configRecord.samplesPerFrame);
  const samplesPerFrame =
    rawSamplesPerFrame !== null &&
    Number.isInteger(rawSamplesPerFrame) &&
    rawSamplesPerFrame >= 2
      ? rawSamplesPerFrame
      : null;

  const rawDoubleClickMs =
    configRecord === null ? null : asPositiveNumber(configRecord.doubleClickMs);
  const doubleClickMs =
    rawDoubleClickMs !== null && Number.isInteger(rawDoubleClickMs)
      ? rawDoubleClickMs
      : null;

  const waveform = parseWaveform(record.waveform, receivedAt, warnings);
  const sweep = parseSweep(record.sweep, receivedAt, warnings);

  if (waveform === null && sweep === null) {
    return {
      ok: false,
      error: '会话里没有可显示的波形或扫频数据',
    };
  }

  return {
    ok: true,
    session: {
      exportedAt,
      demo: record.demo === true,
      protocol: asString(record.protocol) ?? 'unknown',
      firmwareVersion: asString(record.firmwareVersion) ?? '',
      deviceState: asString(record.deviceState) ?? '',
      resistance: parseResistance(record.resistance, warnings),
      config,
      samplesPerFrame,
      sweepConfig,
      doubleClickMs,
      waveform,
      sweep,
      warnings,
    },
  };
}
