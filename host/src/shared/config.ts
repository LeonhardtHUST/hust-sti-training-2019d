/**
 * 上位机默认参数。
 *
 * 这里只放“可以独立覆盖的默认值”，不参与协议解析状态。电压换算与固件
 * `signal_analysis.h` 的默认值保持一致，用户可在 UI 里按实测标定值覆盖。
 */

import type { AnalysisConfig } from '../core/analysis/waveform.ts';

/** 与固件 SA_ADC_VREF_V / SA_ADC_FULL_SCALE / SA_FRONTEND_INPUT_SCALE 对齐。 */
export const DEFAULT_ANALYSIS_CONFIG: Readonly<AnalysisConfig> = {
  vref: 3.0,
  frontendScale: 1.0,
  fullScale: 4096,
  samplesPerPeriod: 400,
};

/** 单次采集一帧的点数（与固件 ACQ_SAMPLES_PER_CHANNEL 一致）。 */
export const DEFAULT_SAMPLES_PER_FRAME = 800;

/** 扫频数据行空闲多久视为一次扫频结束。 */
export const DEFAULT_SWEEP_IDLE_MS = 250;
