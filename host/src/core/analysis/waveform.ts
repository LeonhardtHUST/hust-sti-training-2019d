/**
 * 波形电压换算与参数分析（主机侧，纯计算）。
 *
 * 算法与固件 signal_analysis.c 保持一致：
 *   - 800 点一帧、400 点/周期（1 kHz @ 400 kHz 触发）、100 点 = 90° 移相；
 *   - 直流 = 整帧均值；
 *   - Vpp = 去直流后的 max - min；
 *   - 相位用正交法 I/Q，最后取 |atan2(Q, I)|，收敛到 0..180°。
 *
 * 与固件不同的是，这里额外返回整帧电压数组（含直流），UI 可以直接拿去绘图。
 */

import type { Sample } from '../types.ts';

/** 与固件 SA_ADC_* 宏对应的主机侧配置。 */
export type AnalysisConfig = {
  vref: number;
  frontendScale: number;
  fullScale?: number;
  samplesPerPeriod?: number;
};

export type WaveformAnalysis = {
  /** CH1 整帧电压，单位 V。 */
  ch1Volts: number[];
  /** CH2 整帧电压，单位 V。 */
  ch2Volts: number[];
  ch1Vpp: number;
  ch2Vpp: number;
  ch1Dc: number;
  ch2Dc: number;
  /** 相位差大小（0..180°），不区分超前 / 滞后。 */
  phaseDeg: number;
};

const DEFAULT_FULL_SCALE = 4096;
const DEFAULT_SAMPLES_PER_PERIOD = 400;

/** ADC 码值 -> 输入端电压：code / fullScale × VREF × frontendScale。 */
export function toVolts(code: number, config: AnalysisConfig): number {
  const fullScale = config.fullScale ?? DEFAULT_FULL_SCALE;
  if (!Number.isFinite(fullScale) || fullScale === 0) {
    return 0;
  }
  return (code / fullScale) * config.vref * config.frontendScale;
}

function mean(values: number[]): number {
  if (values.length === 0) {
    return 0;
  }
  let sum = 0;
  for (const value of values) {
    sum += value;
  }
  return sum / values.length;
}

function peakToPeak(values: number[]): number {
  if (values.length === 0) {
    return 0;
  }
  let min = Number.POSITIVE_INFINITY;
  let max = Number.NEGATIVE_INFINITY;
  for (const value of values) {
    if (value < min) {
      min = value;
    }
    if (value > max) {
      max = value;
    }
  }
  return max - min;
}

export function analyzeWaveform(
  samples: Sample[],
  config: AnalysisConfig,
): WaveformAnalysis {
  const ch1Volts = new Array<number>(samples.length);
  const ch2Volts = new Array<number>(samples.length);

  for (let index = 0; index < samples.length; index += 1) {
    const sample = samples[index]!;
    ch1Volts[index] = toVolts(sample.ch1, config);
    ch2Volts[index] = toVolts(sample.ch2, config);
  }

  const ch1Dc = mean(ch1Volts);
  const ch2Dc = mean(ch2Volts);
  const ch1Vpp = peakToPeak(ch1Volts);
  const ch2Vpp = peakToPeak(ch2Volts);

  const samplesPerPeriod = Math.floor(
    config.samplesPerPeriod ?? DEFAULT_SAMPLES_PER_PERIOD,
  );
  let phaseDeg = 0;

  if (samplesPerPeriod >= 4 && samples.length > 0) {
    const shift = Math.floor(samplesPerPeriod / 4);
    const length = Math.min(samplesPerPeriod, samples.length - shift);

    if (length > 0) {
      let inPhase = 0;
      let quadrature = 0;

      for (let index = 0; index < length; index += 1) {
        const ch1 = ch1Volts[index]! - ch1Dc;
        const ch2 = ch2Volts[index]! - ch2Dc;
        const ch2Shifted = ch2Volts[index + shift]! - ch2Dc;

        inPhase += ch1 * ch2;
        quadrature += ch1 * ch2Shifted;
      }

      phaseDeg = Math.abs((Math.atan2(quadrature, inPhase) * 180) / Math.PI);
    }
  }

  return {
    ch1Volts,
    ch2Volts,
    ch1Vpp,
    ch2Vpp,
    ch1Dc,
    ch2Dc,
    phaseDeg,
  };
}
