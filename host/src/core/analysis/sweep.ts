/**
 * 扫频曲线派生量：中频增益与 -3 dB 截止频率。
 *
 * 与固件 sweep_math.c 的 sweep_cutoff_hz() 对齐：
 *   - 中频增益取所有有限频点增益的最大值；
 *   - 阈值 = midGainDb - 3 dB；
 *   - 在按频率升序排列后，找第一个从 >= 阈值跌到 < 阈值的相邻区间；
 *   - 在该区间内按 log10(f) 线性插值；
 *   - 整条曲线没有下降交点时返回 0。
 */

import type { SweepPoint } from '../types.ts';

export type SweepAnalysis = {
  midGainDb: number;
  cutoffHz: number;
};

export function analyzeSweep(points: SweepPoint[]): SweepAnalysis {
  const ordered = points
    .filter(
      (point) =>
        Number.isFinite(point.freqHz) &&
        point.freqHz > 0 &&
        Number.isFinite(point.gainDb),
    )
    .slice()
    .sort((left, right) => left.freqHz - right.freqHz);

  if (ordered.length === 0) {
    return { midGainDb: 0, cutoffHz: 0 };
  }

  let midGainDb = Number.NEGATIVE_INFINITY;
  for (const point of ordered) {
    if (point.gainDb > midGainDb) {
      midGainDb = point.gainDb;
    }
  }
  if (!Number.isFinite(midGainDb)) {
    return { midGainDb: 0, cutoffHz: 0 };
  }

  const thresholdDb = midGainDb - 3;

  for (let index = 1; index < ordered.length; index += 1) {
    const previous = ordered[index - 1]!;
    const current = ordered[index]!;

    if (previous.gainDb >= thresholdDb && current.gainDb < thresholdDb) {
      const f0 = previous.freqHz;
      const f1 = current.freqHz;

      if (f1 <= f0) {
        return { midGainDb, cutoffHz: f1 };
      }

      const ratio = (thresholdDb - previous.gainDb) / (current.gainDb - previous.gainDb);
      const logF = Math.log10(f0) + ratio * (Math.log10(f1) - Math.log10(f0));
      const cutoffHz = 10 ** logF;

      if (!Number.isFinite(cutoffHz) || cutoffHz < 0) {
        return { midGainDb, cutoffHz: 0 };
      }
      return { midGainDb, cutoffHz };
    }
  }

  return { midGainDb, cutoffHz: 0 };
}
