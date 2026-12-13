/**
 * 上位机共享核心的公共入口。
 *
 * UI 只从这里导入（浏览器经 /src/core/index.ts 加载），不要在 UI 里重复实现
 * 拼帧、CSV 校验或电压换算。所有模块都不依赖 Node / DOM，纯计算与状态机，
 * 可直接在 node:test 与浏览器中运行。
 */

export type * from './types.ts';

export { LineSplitter } from './line-splitter.ts';

export {
  SWEEP_EXPORT_HEADER,
  isSweepFileHeader,
  parseSweepCsvFile,
} from './import/sweep-file.ts';
export type { SweepCsvImport, SweepCsvImportResult } from './import/sweep-file.ts';
export { parseSessionFile } from './import/session-file.ts';
export type {
  ImportedSession,
  SessionImportResult,
  SessionSnapshot,
} from './import/session-file.ts';

export { WaveformAssembler } from './protocol/firewater.ts';
export {
  SWEEP_CSV_HEADER,
  SweepAssembler,
  isSweepHeader,
  isValidSweepPoint,
  parseSweepPoint,
} from './protocol/sweep-csv.ts';
export { ProtocolRouter } from './protocol/router.ts';
export type { ProtocolRouterOptions } from './protocol/router.ts';
export { CommandQueue, encodeCommand, parseControlLine } from './protocol/commands.ts';
export type { CommandTransport } from './protocol/commands.ts';

export {
  DEFAULT_SWEEP_CONFIG,
  DOUBLE_CLICK_LEVELS,
  DOUBLE_CLICK_LIMITS,
  SWEEP_LIMITS,
  SWEEP_PRESETS,
  clickTestCommand,
  doubleClickCommand,
  estimateSweepMs,
  sweepFrequencies,
  matchSweepPreset,
  sweepConfigCommand,
  validateSweepConfig,
} from './sweep-config.ts';
export type { DoubleClickLevel, SweepConfig, SweepPreset } from './sweep-config.ts';

export {
  FAULT_CODES,
  FAULT_FLAG_AMBIGUOUS,
  FAULT_FLAG_BASELINE,
  FAULT_FLAG_C1_DOUBLE_UNOBSERVABLE,
  FAULT_VALID_GAIN,
  FAULT_VALID_HIGH,
  FAULT_VALID_LOW,
  FAULT_VALID_RIN,
  FAULT_VALID_ROUT,
  classifyFault,
  diagnoseFault,
  extractFaultFeatures,
  faultAdviceZh,
  faultLabelZh,
} from './fault-diag.ts';
export type {
  FaultCode,
  FaultFeatures,
  FaultInput,
  FaultPoint,
  FaultResult,
} from './fault-diag.ts';

export { analyzeWaveform, toVolts } from './analysis/waveform.ts';
export type { AnalysisConfig, WaveformAnalysis } from './analysis/waveform.ts';
export { analyzeSweep } from './analysis/sweep.ts';
export type { SweepAnalysis } from './analysis/sweep.ts';
export { fitBodeCurve } from './analysis/bode-fit.ts';
export type {
  BodeFitInput,
  BodeFitOptions,
  BodeFitResult,
} from './analysis/bode-fit.ts';

export {
  DEFAULT_ANALYSIS_CONFIG,
  DEFAULT_SAMPLES_PER_FRAME,
  DEFAULT_SWEEP_IDLE_MS,
} from '../shared/config.ts';
