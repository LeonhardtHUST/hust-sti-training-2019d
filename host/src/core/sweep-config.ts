/**
 * 运行时扫频参数与双击窗口：挡位、边界校验和命令编码。
 *
 * 固件用 `W <fmin> <fmax> <points> <settle_ms>` 与 `D <ms>` 接收这些值，
 * 这里集中保存与固件 `Core/Inc/measurement.h` / `Core/Inc/key.h` 对齐的边界。
 * 浏览器 UI、Node 测试和导出都从这里取值，避免三处各写一套数字。
 */

import type { Command } from './types.ts';

/** 固件接受的扫频范围与点数边界，必须与 measurement.h 的宏一致。 */
export const SWEEP_LIMITS = {
  minHz: 2,
  maxHz: 1000000,
  minPoints: 2,
  maxPoints: 128,
  minSettleMs: 5,
  maxSettleMs: 200,
  /** 固件单次扫频耗时上限（估计值），超出时上位机拒绝。 */
  maxDurationMs: 20000,
} as const;

/**
 * 单频点的固定开销估计：DDS 写频 + 分析。
 * 只用于给用户一个扫频时间量级，不是固件测量值。
 */
const POINT_OVERHEAD_MS = 25;

export type SweepConfig = {
  fMinHz: number;
  fMaxHz: number;
  points: number;
  settleMs: number;
};

export type SweepPreset = {
  id: string;
  label: string;
  config: SweepConfig;
};

/** 默认挡位与固件上电默认值一致：2 Hz–1 MHz、101 点、10 ms。 */
export const DEFAULT_SWEEP_CONFIG: SweepConfig = {
  fMinHz: 2,
  fMaxHz: 1000000,
  points: 101,
  settleMs: 10,
};

/** 常用挡位；按扫频时长从短到长排列。 */
export const SWEEP_PRESETS: readonly SweepPreset[] = [
  {
    id: 'fast',
    label: '快速：51 点 / 5 ms',
    config: { fMinHz: 2, fMaxHz: 1000000, points: 51, settleMs: 5 },
  },
  {
    id: 'standard',
    label: '标准：101 点 / 10 ms（默认）',
    config: DEFAULT_SWEEP_CONFIG,
  },
  {
    id: 'fine',
    label: '精细：121 点 / 10 ms',
    config: { fMinHz: 2, fMaxHz: 1000000, points: 121, settleMs: 10 },
  },
  {
    id: 'audio',
    label: '音频段：100 Hz–20 kHz / 81 点',
    config: { fMinHz: 100, fMaxHz: 20000, points: 81, settleMs: 10 },
  },
  {
    id: 'high',
    label: '高频段：1 kHz–1 MHz / 61 点',
    config: { fMinHz: 1000, fMaxHz: 1000000, points: 61, settleMs: 10 },
  },
];

/** 固件 key.h 接受的双击窗口范围。 */
export const DOUBLE_CLICK_LIMITS = {
  minMs: 150,
  maxMs: 750,
  defaultMs: 450,
} as const;

export type DoubleClickLevel = {
  ms: number;
  label: string;
};

/** 双击挡位；450 ms 为当前固件默认值。 */
export const DOUBLE_CLICK_LEVELS: readonly DoubleClickLevel[] = [
  { ms: 200, label: '很快（200 ms）' },
  { ms: 300, label: '快（300 ms）' },
  { ms: 450, label: '标准（450 ms，默认）' },
  { ms: 600, label: '慢（600 ms）' },
  { ms: 750, label: '很慢（750 ms）' },
];

function isIntegerIn(value: number, min: number, max: number): boolean {
  return Number.isInteger(value) && value >= min && value <= max;
}

/** 与固件一致，保留整 Hz、端点和可容纳的 1 kHz 参考点。 */
export function sweepFrequencies({ fMinHz, fMaxHz, points }: SweepConfig): number[] {
  if (!isIntegerIn(points, SWEEP_LIMITS.minPoints, SWEEP_LIMITS.maxPoints)) return [];
  const last = points - 1;
  // 与固件 float / powf 的各步舍入一致，避免高频点相差 1 Hz。
  const f32 = Math.fround;
  const ratio = f32(fMaxHz / fMinHz);
  let anchor = -1;
  if (fMinHz < 1000 && fMaxHz > 1000 && points >= 3) {
    const ideal = Math.round(last * Math.log(1000 / fMinHz) / Math.log(ratio));
    const lower = Math.max(1, last - (fMaxHz - 1000));
    const upper = Math.min(last - 1, 1000 - fMinHz);
    anchor = Math.min(upper, Math.max(lower, ideal));
  }
  const frequencies: number[] = [];
  let previous = fMinHz - 1;
  for (let i = 0; i <= last; i++) {
    let ceiling = fMaxHz - (last - i);
    if (i < anchor) ceiling = Math.min(ceiling, 1000 - (anchor - i));
    const scaled = f32(fMinHz * f32(ratio ** f32(i / last)));
    const rounded = Math.floor(f32(scaled + 0.5));
    previous = i === anchor ? 1000 : Math.min(ceiling, Math.max(previous + 1, rounded));
    frequencies.push(previous);
  }
  return frequencies;
}

/** 按整 Hz 对数频点估算两周期采样时间及固定开销。 */
export function estimateSweepMs(config: SweepConfig): number {
  let total = config.points * (config.settleMs + POINT_OVERHEAD_MS);
  for (const hz of sweepFrequencies(config)) total += Math.ceil(2000 / hz);
  return total;
}

/**
 * 校验扫频参数。
 * @returns 错误说明；合法时返回 null。
 */
export function validateSweepConfig(config: SweepConfig): string | null {
  if (
    !isIntegerIn(config.fMinHz, SWEEP_LIMITS.minHz, SWEEP_LIMITS.maxHz) ||
    !isIntegerIn(config.fMaxHz, SWEEP_LIMITS.minHz, SWEEP_LIMITS.maxHz)
  ) {
    return `频率必须是 ${SWEEP_LIMITS.minHz}–${SWEEP_LIMITS.maxHz} Hz 的整数`;
  }
  if (config.fMinHz >= config.fMaxHz) {
    return '起始频率必须小于终止频率';
  }
  if (!isIntegerIn(config.points, SWEEP_LIMITS.minPoints, SWEEP_LIMITS.maxPoints)) {
    return `点数必须是 ${SWEEP_LIMITS.minPoints}–${SWEEP_LIMITS.maxPoints} 的整数`;
  }
  if (config.points > config.fMaxHz - config.fMinHz + 1) {
    return '点数超过频段内可用的整数频率数';
  }
  if (
    !isIntegerIn(config.settleMs, SWEEP_LIMITS.minSettleMs, SWEEP_LIMITS.maxSettleMs)
  ) {
    return `稳定等待必须是 ${SWEEP_LIMITS.minSettleMs}–${SWEEP_LIMITS.maxSettleMs} ms 的整数`;
  }
  if (estimateSweepMs(config) > SWEEP_LIMITS.maxDurationMs) {
    return `预计扫频时间超过 ${SWEEP_LIMITS.maxDurationMs / 1000} s，请减少点数或稳定等待`;
  }
  return null;
}

/** 把扫频参数编码成一行 W 命令。调用者应先 validateSweepConfig()。 */
export function sweepConfigCommand(config: SweepConfig): Command {
  return `W ${config.fMinHz} ${config.fMaxHz} ${config.points} ${config.settleMs}`;
}

/** 把双击窗口编码成 D 命令；越界时夹到固件允许范围。 */
export function doubleClickCommand(ms: number): Command {
  const clamped = Math.min(
    DOUBLE_CLICK_LIMITS.maxMs,
    Math.max(DOUBLE_CLICK_LIMITS.minMs, Math.round(ms)),
  );
  return `D ${clamped}`;
}

/** 进入 / 退出板载 KEY1 交互测试。 */
export function clickTestCommand(enabled: boolean): Command {
  return `T ${enabled ? 1 : 0}`;
}

/** 找与给定参数完全一致的挡位，用于把设备回报的配置映射回下拉框。 */
export function matchSweepPreset(config: SweepConfig): SweepPreset | null {
  return (
    SWEEP_PRESETS.find(
      (preset) =>
        preset.config.fMinHz === config.fMinHz &&
        preset.config.fMaxHz === config.fMaxHz &&
        preset.config.points === config.points &&
        preset.config.settleMs === config.settleMs,
    ) ?? null
  );
}
