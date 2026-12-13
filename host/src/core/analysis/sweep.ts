/** 扫频与诊断共用 1 kHz 增益，沿 log(f) 向两侧找最近的 −3 dB 交点。 */
type GainPoint = { freqHz: number; gainDb: number };

export type SweepAnalysis = {
  /** 频段不覆盖 1 kHz 时为 NaN，界面显示不可用。 */
  midGainDb: number;
  lowCutoffHz: number;
  cutoffHz: number;
};

const REFERENCE_HZ = 1000;

/** 输入为频率升序的有效点，禁止在测量带宽外推算增益。 */
export function gainAt(points: readonly GainPoint[], hz: number): number | null {
  const index = points.findIndex((point) => point.freqHz >= hz);
  if (index < 0) return null;
  const right = points[index]!;
  if (right.freqHz === hz) return right.gainDb;
  if (index === 0) return null;
  const left = points[index - 1]!;
  const t = Math.log(hz / left.freqHz) / Math.log(right.freqHz / left.freqHz);
  return left.gainDb + t * (right.gainDb - left.gainDb);
}

function cutoff(points: readonly GainPoint[], mid: number, direction: 1 | -1): number {
  const threshold = mid - 3;
  let inner = { freqHz: REFERENCE_HZ, gainDb: mid };
  const start = direction === 1 ? 0 : points.length - 1;
  for (let i = start; i >= 0 && i < points.length; i += direction) {
    const outer = points[i]!;
    if ((outer.freqHz - REFERENCE_HZ) * direction <= 0) continue;
    if (outer.gainDb === threshold) return outer.freqHz;
    if (outer.gainDb < threshold) {
      const t = (threshold - inner.gainDb) / (outer.gainDb - inner.gainDb);
      return inner.freqHz * (outer.freqHz / inner.freqHz) ** t;
    }
    inner = outer;
  }
  return 0;
}

export function analyzeSweep(points: readonly GainPoint[]): SweepAnalysis {
  const ordered = points
    .filter((p) => Number.isFinite(p.freqHz) && p.freqHz > 0 && Number.isFinite(p.gainDb))
    .sort((a, b) => a.freqHz - b.freqHz);
  const midGainDb = gainAt(ordered, REFERENCE_HZ);
  if (midGainDb === null) {
    return { midGainDb: Number.NaN, lowCutoffHz: 0, cutoffHz: 0 };
  }
  return {
    midGainDb,
    lowCutoffHz: cutoff(ordered, midGainDb, -1),
    cutoffHz: cutoff(ordered, midGainDb, 1),
  };
}
