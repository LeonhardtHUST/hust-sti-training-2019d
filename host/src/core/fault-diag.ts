/**
 * 2019D 被测放大器故障范式动态分析（TypeScript 版）。
 *
 * 与固件 app/src/fault_diag.c 使用同一套特征、模板区间和歧义合并规则：
 *   - 输入：1 kHz 的 Rin / Rout，以及 100 Hz–100 kHz 的扫频曲线；
 *   - 特征：中频增益、低频滚降、3 kHz→50 kHz 高频跌落、低/高端 -3 dB；
 *   - 模板：R1–R4 开路/短路、C1/C2/C3 开路、C2/C3 翻倍；
 *   - R2 开路与 R4 短路在现有端口上不可区分，返回 R2O_R4S；
 *   - C1 翻倍在 100 Hz 以上不可观测，正常结果带 c1DoubleUnobservable。
 *
 * 纯计算，不依赖 DOM / Node / Web Serial，浏览器与 node:test 共用。
 */

import type { SweepPoint } from './types.ts';

export const FAULT_CODES = [
  'NONE',
  'R1_OPEN',
  'R1_SHORT',
  'R2_OPEN',
  'R2_SHORT',
  'R3_OPEN',
  'R3_SHORT',
  'R4_OPEN',
  'R4_SHORT',
  'C1_OPEN',
  'C2_OPEN',
  'C2_DOUBLE',
  'C3_OPEN',
  'C3_DOUBLE',
  'R2O_R4S',
  'UNKNOWN',
] as const;

export type FaultCode = (typeof FAULT_CODES)[number];

export const FAULT_VALID_RIN = 1 << 0;
export const FAULT_VALID_ROUT = 1 << 1;
export const FAULT_VALID_GAIN = 1 << 2;
export const FAULT_VALID_LOW = 1 << 3;
export const FAULT_VALID_HIGH = 1 << 4;

export const FAULT_FLAG_C1_DOUBLE_UNOBSERVABLE = 1 << 0;
export const FAULT_FLAG_AMBIGUOUS = 1 << 1;
export const FAULT_FLAG_BASELINE = 1 << 2;

export type FaultPoint = {
  freqHz: number;
  gainDb: number;
};

export type FaultInput = {
  rinOhm: number;
  routOhm: number;
  /** 频率升序的扫频点；可直接传 SweepPoint[]。 */
  points: readonly (FaultPoint | SweepPoint)[];
};

export type FaultFeatures = {
  rinOhm: number;
  routOhm: number;
  gainMidDb: number;
  gainLowDb: number;
  gainRefDb: number;
  gainHighDb: number;
  lowShapeDb: number;
  hfDroopDb: number;
  fLowHz: number;
  fHighHz: number;
  validMask: number;
};

export type FaultResult = {
  code: FaultCode;
  confidence: number;
  runnerUp: FaultCode;
  runnerUpConfidence: number;
  flags: number;
  features: FaultFeatures;
};

type FaultTemplate = {
  code: FaultCode;
  rin: [number, number];
  rout: [number, number];
  gain: [number, number];
  low: [number, number];
  hf: [number, number];
  fh: [number, number];
};

const NA_LOW = 1;
const NA_HIGH = 1e9;
const W_RIN = 3;
const W_ROUT = 3;
const W_GAIN = 3;
const W_LOW = 2;
const W_HF = 1;
const W_FH = 1;

/** 与 app/src/fault_diag.c 的 s_templates 一一对应，改一处必须同步另一处。 */
const TEMPLATES: readonly FaultTemplate[] = [
  { code: 'NONE', rin: [1400, 4000], rout: [1400, 2800], gain: [35, 52], low: [5, 13], hf: [-0.2, 0.8], fh: [NA_LOW, NA_HIGH] },
  { code: 'R1_OPEN', rin: [12000, 19000], rout: [1400, 2800], gain: [-70, -25], low: [20, 90], hf: [-5, 5], fh: [NA_LOW, NA_HIGH] },
  { code: 'R1_SHORT', rin: [0, 80], rout: [0, 25], gain: [-240, -70], low: [-20, 20], hf: [-5, 5], fh: [NA_LOW, NA_HIGH] },
  { code: 'R2_OPEN', rin: [10, 70], rout: [5, 60], gain: [8, 24], low: [5, 30], hf: [-5, 5], fh: [NA_LOW, NA_HIGH] },
  { code: 'R2_SHORT', rin: [0, 80], rout: [1400, 2800], gain: [-280, -90], low: [-20, 20], hf: [-5, 5], fh: [NA_LOW, NA_HIGH] },
  { code: 'R3_OPEN', rin: [40, 500], rout: [20, 500], gain: [-70, -5], low: [-10, 30], hf: [-5, 5], fh: [NA_LOW, NA_HIGH] },
  { code: 'R3_SHORT', rin: [1400, 4000], rout: [0, 20], gain: [-240, -80], low: [-20, 20], hf: [-5, 5], fh: [NA_LOW, NA_HIGH] },
  { code: 'R4_OPEN', rin: [8000, 13000], rout: [1400, 2800], gain: [-70, -25], low: [20, 90], hf: [-5, 5], fh: [NA_LOW, NA_HIGH] },
  { code: 'R4_SHORT', rin: [5, 70], rout: [5, 60], gain: [8, 24], low: [5, 30], hf: [-5, 5], fh: [NA_LOW, NA_HIGH] },
  { code: 'C1_OPEN', rin: [45000, 1e15], rout: [1400, 2800], gain: [-200, -30], low: [10, 90], hf: [-5, 5], fh: [NA_LOW, NA_HIGH] },
  { code: 'C2_OPEN', rin: [5000, 16000], rout: [1400, 2800], gain: [2, 9], low: [-1, 2], hf: [-5, 5], fh: [NA_LOW, NA_HIGH] },
  { code: 'C2_DOUBLE', rin: [1200, 3500], rout: [1400, 2800], gain: [35, 52], low: [2, 6.5], hf: [-5, 5], fh: [NA_LOW, NA_HIGH] },
  { code: 'C3_OPEN', rin: [1400, 4000], rout: [1400, 2800], gain: [35, 52], low: [5, 13], hf: [-0.6, 0.05], fh: [NA_LOW, NA_HIGH] },
  { code: 'C3_DOUBLE', rin: [1400, 4000], rout: [1400, 2800], gain: [35, 52], low: [5, 13], hf: [0.8, 3], fh: [50000, 100000] },
];

const LABELS_ZH: Readonly<Record<FaultCode, string>> = {
  NONE: '未检出故障',
  R1_OPEN: 'R1 开路',
  R1_SHORT: 'R1 短路',
  R2_OPEN: 'R2 开路',
  R2_SHORT: 'R2 短路',
  R3_OPEN: 'R3 开路',
  R3_SHORT: 'R3 短路',
  R4_OPEN: 'R4 开路',
  R4_SHORT: 'R4 短路',
  C1_OPEN: 'C1 开路',
  C2_OPEN: 'C2 开路',
  C2_DOUBLE: 'C2 容量翻倍',
  C3_OPEN: 'C3 开路',
  C3_DOUBLE: 'C3 容量翻倍',
  R2O_R4S: 'R2 开路 / R4 短路（不可区分）',
  UNKNOWN: '证据不足',
};

/** 供 UI 显示的中文标签。 */
export function faultLabelZh(code: FaultCode): string {
  return LABELS_ZH[code];
}

/** 供 UI 显示的处理建议。 */
export function faultAdviceZh(code: FaultCode): string {
  switch (code) {
    case 'NONE':
      return '未发现 R1–R4、C1–C3 的明显偏差。C1 容量翻倍在 100 Hz 以上不可观测。';
    case 'R1_OPEN':
    case 'R1_SHORT':
      return '检查 R1（43 kΩ）焊接与跳线 H1；开路会失去基极偏置，短路会使基极直接接电源。';
    case 'R2_OPEN':
    case 'R2_SHORT':
      return '检查 R2（15 kΩ）焊接与跳线 H2；开路使偏置电流过大进入饱和，短路使基极接地。';
    case 'R3_OPEN':
    case 'R3_SHORT':
      return '检查 R3（2 kΩ）集电极负载；开路时输出无直流通路，短路时输出被接到电源。';
    case 'R4_OPEN':
    case 'R4_SHORT':
      return '检查 R4（1 kΩ）发射极电阻与跳线 H4；开路使晶体管截止，短路使发射极直接接地。';
    case 'C1_OPEN':
      return '检查 C1（10 µF）输入耦合电容及极性；开路时输入信号无法进入基极。';
    case 'C2_OPEN':
      return '检查 C2（47 µF）发射极旁路电容；开路时交流增益降到约 R3/R4≈2 倍。';
    case 'C2_DOUBLE':
      return 'C2 实测容量约为标称两倍，低频旁路更充分；检查是否误装 94 µF 或并联了电容。';
    case 'C3_OPEN':
      return '检查 C3（470 pF）高频补偿电容；开路时高频端不再滚降，上限频率升高。';
    case 'C3_DOUBLE':
      return 'C3 实测容量约为标称两倍，上限频率约减半；检查是否误装 940 pF 或并联了电容。';
    case 'R2O_R4S':
      return 'R2 开路与 R4 短路都会让 9013 饱和，现有端口无法唯一区分；请先查 R2/H2，再查 R4/H4。';
    case 'UNKNOWN':
    default:
      return '测量数据不足或偏离所有模板；请确认 Rin/Rout/扫频都完成，并检查接线与通道校准。';
  }
}

function finitePositive(value: number): boolean {
  return Number.isFinite(value) && value > 0;
}

function gainAt(points: readonly FaultPoint[], freqHz: number): number | null {
  if (points.length === 0 || !finitePositive(freqHz)) {
    return null;
  }
  if (points.length === 1) {
    return Number.isFinite(points[0]!.gainDb) ? points[0]!.gainDb : null;
  }
  if (freqHz <= points[0]!.freqHz) {
    return Number.isFinite(points[0]!.gainDb) ? points[0]!.gainDb : null;
  }
  const last = points[points.length - 1]!;
  if (freqHz >= last.freqHz) {
    return Number.isFinite(last.gainDb) ? last.gainDb : null;
  }

  for (let index = 1; index < points.length; index += 1) {
    const previous = points[index - 1]!;
    const current = points[index]!;
    if (current.freqHz <= previous.freqHz || freqHz > current.freqHz) {
      continue;
    }
    if (!Number.isFinite(previous.gainDb) || !Number.isFinite(current.gainDb)) {
      return null;
    }
    const t = Math.log10(freqHz / previous.freqHz) / Math.log10(current.freqHz / previous.freqHz);
    const result = previous.gainDb + t * (current.gainDb - previous.gainDb);
    return Number.isFinite(result) ? result : null;
  }
  return null;
}

/** 低端 -3 dB 交叉：从阈值以下首次回到阈值以上。 */
function lowCutoffHz(points: readonly FaultPoint[], thresholdDb: number): number {
  for (let index = 1; index < points.length; index += 1) {
    const previous = points[index - 1]!;
    const current = points[index]!;
    if (
      !Number.isFinite(previous.gainDb) ||
      !Number.isFinite(current.gainDb)
    ) {
      continue;
    }
    if (previous.gainDb < thresholdDb && current.gainDb >= thresholdDb) {
      if (
        previous.freqHz <= 0 ||
        current.freqHz <= previous.freqHz ||
        previous.gainDb === current.gainDb
      ) {
        return current.freqHz;
      }
      const t = (thresholdDb - previous.gainDb) / (current.gainDb - previous.gainDb);
      const value = 10 ** (Math.log10(previous.freqHz) + t * (Math.log10(current.freqHz) - Math.log10(previous.freqHz)));
      return Number.isFinite(value) ? value : 0;
    }
  }
  return 0;
}

/** 高端 -3 dB 交叉：从阈值以上首次跌到阈值以下。 */
function highCutoffHz(points: readonly FaultPoint[], thresholdDb: number): number {
  for (let index = 1; index < points.length; index += 1) {
    const previous = points[index - 1]!;
    const current = points[index]!;
    if (
      !Number.isFinite(previous.gainDb) ||
      !Number.isFinite(current.gainDb)
    ) {
      continue;
    }
    if (previous.gainDb >= thresholdDb && current.gainDb < thresholdDb) {
      if (
        previous.freqHz <= 0 ||
        current.freqHz <= previous.freqHz ||
        previous.gainDb === current.gainDb
      ) {
        return current.freqHz;
      }
      const t = (thresholdDb - previous.gainDb) / (current.gainDb - previous.gainDb);
      const value = 10 ** (Math.log10(previous.freqHz) + t * (Math.log10(current.freqHz) - Math.log10(previous.freqHz)));
      return Number.isFinite(value) ? value : 0;
    }
  }
  return 0;
}

/** 从 Rin/Rout 与扫频点提取特征；无有效扫频返回 null。 */
export function extractFaultFeatures(input: FaultInput): FaultFeatures | null {
  const points: FaultPoint[] = input.points
    .map((point) => ({ freqHz: point.freqHz, gainDb: point.gainDb }))
    .filter((point) => Number.isFinite(point.freqHz) && point.freqHz > 0);

  const features: FaultFeatures = {
    rinOhm: finitePositive(input.rinOhm) ? input.rinOhm : 0,
    routOhm: finitePositive(input.routOhm) ? input.routOhm : 0,
    gainMidDb: Number.NEGATIVE_INFINITY,
    gainLowDb: 0,
    gainRefDb: 0,
    gainHighDb: 0,
    lowShapeDb: 0,
    hfDroopDb: 0,
    fLowHz: 0,
    fHighHz: 0,
    validMask: 0,
  };
  if (features.rinOhm > 0) {
    features.validMask |= FAULT_VALID_RIN;
  }
  if (features.routOhm > 0) {
    features.validMask |= FAULT_VALID_ROUT;
  }
  if (points.length < 3 || points.length > 128) {
    return null;
  }

  let mid = Number.NEGATIVE_INFINITY;
  let low = 0;
  let haveLow = false;
  for (const point of points) {
    if (!Number.isFinite(point.gainDb)) {
      continue;
    }
    if (point.gainDb > mid) {
      mid = point.gainDb;
    }
    if (!haveLow) {
      low = point.gainDb;
      haveLow = true;
    }
  }
  if (!Number.isFinite(mid) || !haveLow) {
    return null;
  }

  const fMin = points[0]!.freqHz;
  const fMax = points[points.length - 1]!.freqHz;
  const ref = gainAt(points, 1000);
  const midRef = gainAt(points, 3000);
  const highProbe = fMax < 50000 ? fMax : 50000;
  const high = gainAt(points, highProbe);

  features.gainMidDb = mid;
  features.gainLowDb = low;
  features.gainRefDb = ref ?? low;
  features.gainHighDb = high ?? features.gainRefDb;
  features.lowShapeDb = mid - low;
  features.hfDroopDb = (midRef ?? features.gainRefDb) - features.gainHighDb;
  features.fLowHz = lowCutoffHz(points, mid - 3);
  features.fHighHz = highCutoffHz(points, mid - 3);
  features.validMask |= FAULT_VALID_GAIN;
  if (fMin <= 150 && fMax >= 1000) {
    features.validMask |= FAULT_VALID_LOW;
  }
  if (fMax >= 20000) {
    features.validMask |= FAULT_VALID_HIGH;
  }
  return features;
}

function scoreLogRange(
  valid: boolean,
  value: number,
  [lo, hi]: [number, number],
  weight: number,
  state: { score: number; total: number },
): void {
  if (!valid || weight <= 0) {
    return;
  }
  state.total += weight;
  if (value >= lo && value <= hi) {
    state.score += weight;
    return;
  }
  const decades = value < lo ? Math.log10(lo / value) : Math.log10(value / hi);
  const penalty = Math.min(1, Number.isFinite(decades) ? Math.max(0, decades) / 0.5 : 1);
  state.score += weight * (1 - penalty);
}

function scoreRange(
  valid: boolean,
  value: number,
  [lo, hi]: [number, number],
  weight: number,
  state: { score: number; total: number },
): void {
  if (!valid || weight <= 0) {
    return;
  }
  state.total += weight;
  if (value >= lo && value <= hi) {
    state.score += weight;
    return;
  }
  if (value === 0 && hi >= NA_HIGH) {
    state.score += weight;
    return;
  }
  const span = hi > lo ? hi - lo : 1;
  const distance = value < lo ? lo - value : value - hi;
  const penalty = distance / span;
  state.score += weight * (1 - Math.min(1, penalty));
}

function templateScore(features: FaultFeatures, template: FaultTemplate): number {
  const state = { score: 0, total: 0 };
  const haveRin = (features.validMask & FAULT_VALID_RIN) !== 0;
  const haveRout = (features.validMask & FAULT_VALID_ROUT) !== 0;
  const haveGain = (features.validMask & FAULT_VALID_GAIN) !== 0;
  const haveLow = (features.validMask & FAULT_VALID_LOW) !== 0;
  const haveHigh = (features.validMask & FAULT_VALID_HIGH) !== 0;

  scoreLogRange(haveRin, features.rinOhm, template.rin, W_RIN, state);
  scoreLogRange(haveRout, features.routOhm, template.rout, W_ROUT, state);
  scoreRange(haveGain, features.gainMidDb, template.gain, W_GAIN, state);
  scoreRange(haveLow, features.lowShapeDb, template.low, W_LOW, state);
  scoreRange(haveHigh, features.hfDroopDb, template.hf, W_HF, state);
  scoreRange(haveHigh, features.fHighHz, template.fh, W_FH, state);

  if (state.total <= 0) {
    return 0;
  }
  return Math.max(0, Math.min(100, (100 * state.score) / state.total));
}

function samePair(a: FaultCode, b: FaultCode, x: FaultCode, y: FaultCode): boolean {
  return (a === x && b === y) || (a === y && b === x);
}

/** 按模板评分并给出故障码；没有有效特征返回 null。 */
export function classifyFault(
  features: FaultFeatures,
  baseline: FaultFeatures | null = null,
): FaultResult | null {
  if (
    (features.validMask &
      (FAULT_VALID_RIN | FAULT_VALID_ROUT | FAULT_VALID_GAIN)) ===
    0
  ) {
    return null;
  }

  let bestCode: FaultCode = 'UNKNOWN';
  let secondCode: FaultCode = 'UNKNOWN';
  let best = -1;
  let second = -1;
  for (const template of TEMPLATES) {
    const pct = templateScore(features, template);
    if (pct > best) {
      second = best;
      secondCode = bestCode;
      best = pct;
      bestCode = template.code;
    } else if (pct > second) {
      second = pct;
      secondCode = template.code;
    }
  }

  const result: FaultResult = {
    code: bestCode,
    confidence: best < 0 ? 0 : Math.round(best),
    runnerUp: secondCode,
    runnerUpConfidence: second < 0 ? 0 : Math.round(second),
    flags: baseline !== null ? FAULT_FLAG_BASELINE : 0,
    features,
  };

  if (best < 45) {
    result.code = 'UNKNOWN';
    result.confidence = best < 0 ? 0 : Math.round(best);
    return result;
  }

  if (samePair(bestCode, secondCode, 'R2_OPEN', 'R4_SHORT') && best - second < 12) {
    result.code = 'R2O_R4S';
    result.confidence = Math.round(best);
    result.runnerUp = bestCode === 'R2_OPEN' ? 'R4_SHORT' : 'R2_OPEN';
    result.runnerUpConfidence = Math.round(second);
    result.flags |= FAULT_FLAG_AMBIGUOUS;
    return result;
  }

  if (samePair(bestCode, secondCode, 'C3_OPEN', 'NONE') && best - second < 12) {
    let c3Open: boolean;
    if (baseline !== null && (baseline.validMask & FAULT_VALID_HIGH) !== 0) {
      c3Open = baseline.hfDroopDb - features.hfDroopDb > 0.15;
    } else {
      c3Open = features.hfDroopDb < 0.05;
    }
    result.code = c3Open ? 'C3_OPEN' : 'NONE';
    result.confidence = c3Open ? 62 : 58;
    result.runnerUp = c3Open ? 'NONE' : 'C3_OPEN';
    result.runnerUpConfidence = 55;
    result.flags |= FAULT_FLAG_AMBIGUOUS;
    if (!c3Open) {
      result.flags |= FAULT_FLAG_C1_DOUBLE_UNOBSERVABLE;
    }
    return result;
  }

  if (samePair(bestCode, secondCode, 'C2_DOUBLE', 'NONE') && best - second < 8) {
    let doubled: boolean;
    if (baseline !== null && (baseline.validMask & FAULT_VALID_LOW) !== 0) {
      doubled = baseline.lowShapeDb - features.lowShapeDb > 2;
    } else {
      doubled = features.lowShapeDb < 6.5;
    }
    result.code = doubled ? 'C2_DOUBLE' : 'NONE';
    result.confidence = doubled ? 65 : 70;
    result.runnerUp = doubled ? 'NONE' : 'C2_DOUBLE';
    result.flags |= FAULT_FLAG_AMBIGUOUS;
    return result;
  }

  if (result.code === 'NONE') {
    result.flags |= FAULT_FLAG_C1_DOUBLE_UNOBSERVABLE;
  }
  return result;
}

/** 提取 + 分类；数据不足返回 null。 */
export function diagnoseFault(
  input: FaultInput,
  baseline: FaultFeatures | null = null,
): FaultResult | null {
  const features = extractFaultFeatures(input);
  if (features === null) {
    return null;
  }
  return classifyFault(features, baseline);
}
