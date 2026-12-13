import type { Sample, SweepPoint } from '../types.ts';
import { analyzeSweep } from './sweep.ts';

/** 只用原始码判定长时间贴轨，不依赖前端电压标度。 */
export function waveformWarning(samples: readonly Sample[]): string {
  if (samples.length < 8) return '';
  const notes: string[] = [];
  for (const key of ['ch1', 'ch2'] as const) {
    const last = samples.at(-1)![key];
    if (last !== 0 && last !== 4095) continue;
    let start = samples.length;
    while (start > 0 && samples[start - 1]![key] === last) start--;
    if (start <= samples.length / 10) {
      notes.push(`${key.toUpperCase()} 末尾 ${samples.length - start}/${samples.length} 点均为 ${last}`);
    }
  }
  return notes.length ? notes.join('，') + '。波形长时间贴轨，不能据此判断正弦幅相。请检查 ADC 输入偏置、共地和调理供电。' : '';
}

export function sweepWarning(points: readonly SweepPoint[]): string {
  if (!points.length) return '';
  const notes: string[] = [];
  if (points.every((p) => p.inputVppMv === 0)) {
    notes.push(`${points.length} 个频点的输入均显示 0 mV，旧固件可能取整，无法核验增益。`);
  }
  const { cutoffHz, midGainDb } = analyzeSweep(points);
  if (cutoffHz > 0) {
    const rebound = points.filter((p) => p.freqHz > cutoffHz && p.gainDb > midGainDb - 3)
      .sort((a, b) => a.freqHz - b.freqHz)[0];
    if (rebound) {
      notes.push(`首个上限交点后，${rebound.freqHz} Hz 已回升至 ${rebound.gainDb} dB，超过 ${(midGainDb - 3).toFixed(2)} dB 阈值。请复测，勿直接认定带宽。`);
    }
  }
  return notes.join(' ');
}
