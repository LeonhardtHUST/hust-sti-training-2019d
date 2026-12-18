/**
 * 浏览器 UI 主程序：串口 -> 协议路由 -> 图表 / 表格 / 日志，以及命令队列和导出。
 *
 * 数据流：
 *   SerialConnection（拼行） -> router.pushLine -> RoutingEvent
 *     control 事件额外交给 CommandQueue.handleLine，匹配命令 Promise；
 *     sweep-point 重置 250 ms 空闲计时器，超时后 router.finishSweep()。
 */

import {
  CommandQueue,
  DEFAULT_ANALYSIS_CONFIG,
  DEFAULT_SAMPLES_PER_FRAME,
  DEFAULT_SWEEP_IDLE_MS,
  LineSplitter,
  ProtocolRouter,
  analyzeSweep,
  analyzeWaveform,
  clickTestCommand,
  diagnoseFault,
  doubleClickCommand,
  estimateSweepMs,
  faultAdviceZh,
  faultLabelZh,
  matchSweepPreset,
  parseControlLine,
  parseSessionFile,
  parseSweepCsvFile,
  sweepConfigCommand,
  validateSweepConfig,
  FAULT_CODES,
  SWEEP_PRESETS,
  SWEEP_EXPORT_HEADER,
  DEFAULT_SWEEP_CONFIG,
} from '../src/core/index.ts';
import type {
  AnalysisConfig,
  Command,
  ControlMessage,
  FaultCode,
  FaultFeatures,
  FaultResult,
  ImportedSession,
  RoutingEvent,
  SessionSnapshot,
  SweepConfig,
  SweepPoint,
  SweepResult,
  WaveformAnalysis,
  WaveformFrame,
} from '../src/core/index.ts';
import { CaptureTimeout, SingleCapture } from './capture.ts';
import { DemoDevice } from './demo.ts';
import { waveformWarning } from '../src/core/analysis/quality.ts';
import { buildSessionZip } from '../src/core/export/session-zip.ts';
import { BodePlot, WaveformPlot, waveformTimeAxis } from './plots.ts';
import { SerialConnection, describePort } from './serial.ts';
import type { SerialStatus } from './serial.ts';
import {
  Ui,
  formatDb,
  formatFrequency,
  formatResistance,
  formatSweepCutoff,
} from './ui.ts';

const ERROR_HINTS: Readonly<Record<string, string>> = {
  BUSY: '设备忙：采集、扫频或电阻测量正在进行，或上一帧尚未取走',
  DDS: 'AD9959 未就绪或板级引脚未配置',
  SWEEP: '扫频启动失败',
  RIN: '输入电阻测量失败',
  ROUT: '输出电阻测量失败',
  ACQ: '采集启动失败',
  SIGNAL: 'ADC 大量零码、满量程或信号异常，请检查 PA0/PA1 偏置、调理电路供电和共地',
  CMD: '设备不认识该命令',
  ARG: '命令参数数量或取值非法',
  RANGE: '扫频参数超出固件允许范围',
  NODATA: '设备没有足够数据做诊断',
  DIAG: '诊断序列失败',
  ERROR: '设备返回错误',
};

const analysisConfig: AnalysisConfig = { ...DEFAULT_ANALYSIS_CONFIG };

/** AD9959 当前配置的输出频率上限：25 MHz × 20 / 2。 */
const DDS_MAX_FREQ_HZ = 250_000_000;
const DDS_MAX_ASF = 1023;

let samplesPerFrame = DEFAULT_SAMPLES_PER_FRAME;
let router = new ProtocolRouter({ samplesPerFrame });

const lineSplitter = new LineSplitter();
const ui = new Ui();
const waveformPlot = new WaveformPlot(ui.waveformPlotContainer);
const bodePlot = new BodePlot(ui.bodePlotContainer);

/** 演示模式的虚拟设备：输出与固件相同的文本行，复用同一条协议路由。 */
const demoDevice = new DemoDevice({
  emit: (line) => {
    handleSerialLine(line);
  },
});

const serial = new SerialConnection(lineSplitter, {
  onLine: (line) => {
    handleSerialLine(line);
  },
  onStatusChange: (status) => {
    handleSerialStatus(status);
  },
  onDisconnect: (reason) => {
    handleUnexpectedDisconnect(reason);
  },
});

const commandQueue = new CommandQueue({
  write: (text: string): Promise<void> => {
    if (demoMode) {
      demoDevice.write(text);
      return Promise.resolve();
    }
    return serial.write(text);
  },
});

let demoMode = false;
let pendingCommands = 0;
let activeCapture: SingleCapture | null = null;
let sweepIdleTimer: ReturnType<typeof setTimeout> | null = null;
let samplesReceived = 0;
let waveformCount = 0;
let importedSource = '';
let importedDemo = false;
let sweepComplete = true;
let sweepTarget = 0;
let sweepFormEdited = false;
let lastFrame: WaveformFrame | null = null;
let lastAnalysis: WaveformAnalysis | null = null;
/** 导入会话时固定波形换算参数；实时波形 / 演示模式会清空。 */
let waveformViewOverride: {
  config: AnalysisConfig;
  meta: string;
  samplesPerFrame: number;
} | null = null;
let lastSweepResult: SweepResult | null = null;
let currentSweepPoints: SweepPoint[] = [];
let sweepInProgress = false;
/** 当前是否由本机启动了持续扫频；设备 @STATUS loop=1 也会同步它。 */
let continuousSweep = false;
let continuousSweepCount = 0;
let grantedPorts: SerialPort[] = [];
let connecting = false;
let disconnecting = false;
let demoBusy = false;
let firmwareVersion = 'unknown';
let lastDeviceState = 'UNKNOWN';
let lastDeviceError = 'NONE';
let lastRinOhm = 0;
let lastRoutOhm = 0;
// 中止和失败后的 IDLE 状态可能携带上一次的值，必须等各自的新报告。
let ignoreCachedResistance = false;
let clickTestActive = false;
let hostClickLastMs: number | null = null;
let faultBaseline: FaultFeatures | null = null;

/** 对话框里显示用的命令名；W/D/T 带参数，直接回显整行太长。 */
function commandLabel(command: Command): string {
  const tag = command.trim().charAt(0);
  switch (tag) {
    case 'W':
      return 'W（扫频参数）';
    case 'K':
      return 'K（DDS 保持）';
    case 'L':
      return 'L（持续扫频）';
    case 'D':
      return 'D（双击窗口）';
    case 'T':
      return 'T（按键测试）';
    case 'F':
      return 'F（故障诊断）';
    default:
      return command;
  }
}

type SweepExportData = {
  points: SweepPoint[];
  midGainDb: number;
  cutoffHz: number;
  complete: boolean;
};

function describeError(error: unknown): string {
  return error instanceof Error ? error.message : String(error);
}

function handleSerialLine(line: string): void {
  const events = router.pushLine(line);

  for (const event of events) {
    if (event.type === 'control') {
      const parsed = parseControlLine(line);
      const consumed = commandQueue.handleLine(line);

      if (parsed.kind === 'unknown') {
        ui.appendLog('warn', `未知控制行：${parsed.raw}`);
      } else {
        const matched = consumed ? '（已匹配命令）' : '';
        ui.appendLog(consumed ? 'ok' : 'rx', `设备应答：${parsed.raw}${matched}`);
      }
    }

    activeCapture?.receive(event);
    handleRoutingEvent(event);
  }
}

function handleRoutingEvent(event: RoutingEvent): void {
  switch (event.type) {
    case 'sample':
      samplesReceived += 1;
      ui.updateSampleCount(samplesReceived);
      break;

    case 'waveform':
      waveformCount += 1;
      ui.updateWaveformCount(waveformCount);
      updateWaveformView(event.frame);
      ui.appendLog(
        'ok',
        `收到波形帧 #${event.frame.seq}（${event.frame.samples.length} 点）`,
      );
      break;

    case 'sweep-header':
      beginSweep();
      break;

    case 'sweep-point':
      addSweepPoint(event.point);
      break;

    case 'sweep-end':
      finishSweep(event.result);
      break;

    case 'control':
      handleControlMessage(event.message);
      break;

    case 'ignored':
      logIgnoredLine(event.line);
      break;
  }
}

function beginSweep(): void {
  clearSweepIdleTimer();
  currentSweepPoints = [];
  sweepInProgress = true;
  ui.sweepQuality.textContent = '';
  ui.extendSweep.hidden = true;
  ui.cutoffDetail.textContent = '正在接收频点…';
  ui.sweepCutoff.textContent = '—';
  ui.updateSweepPointCount(0);
  ui.setSweepProgress(0, 0);
  ui.renderSweepPoints([], '正在接收扫频数据…');
  if (!continuousSweep || continuousSweepCount === 0) {
    ui.appendLog(
      'info',
      continuousSweep ? '收到持续扫频表头，开始接收频点' : '收到扫频表头，开始接收频点',
    );
  }
}

function addSweepPoint(point: SweepPoint): void {
  currentSweepPoints.push(point);
  sweepInProgress = true;
  ui.updateSweepPointCount(currentSweepPoints.length);
  ui.setSweepProgress(currentSweepPoints.length, sweepTarget);
  ui.renderSweepPoints(currentSweepPoints);
  armSweepIdleTimer();
}

function finishSweep(result: SweepResult): void {
  clearSweepIdleTimer();
  sweepInProgress = false;
  currentSweepPoints = [];
  sweepTarget = result.points.length;
  lastSweepResult = result;
  sweepComplete = true;

  ui.renderSweepPoints(result.points);
  ui.updateSweepSummary(result);
  bodePlot.setSweep(result.points, result.midGainDb);

  const cutoff = formatSweepCutoff(result);
  if (continuousSweep) {
    continuousSweepCount += 1;
    ui.appendLog(
      'ok',
      `持续扫频 #${continuousSweepCount} 完成：${result.points.length} 点，中频增益 ${formatDb(result.midGainDb)}，−3 dB 截止 ${cutoff}`,
    );
  } else {
    ui.appendLog(
      'ok',
      `扫频完成：${result.points.length} 点，中频增益 ${formatDb(result.midGainDb)}，−3 dB 截止 ${cutoff}`,
    );
  }

  // 扫频结束后自动做一次本机复核；板载 F 的 @FAULT 会在随后覆盖主结果。
  void runLocalFaultDiagnosis(true);
}

function faultCodeOf(raw: string): FaultCode {
  const upper = raw.trim().toUpperCase();
  return (FAULT_CODES as readonly string[]).includes(upper)
    ? (upper as FaultCode)
    : 'UNKNOWN';
}

function faultState(code: FaultCode): 'ok' | 'fault' | 'warn' {
  if (code === 'NONE') {
    return 'ok';
  }
  return code === 'UNKNOWN' ? 'warn' : 'fault';
}

function faultMetricsText(features: {
  rinOhm: number;
  routOhm: number;
  gainMidDb: number;
  lowShapeDb: number;
  hfDroopDb: number;
  fLowHz: number;
  fHighHz: number;
}): string {
  const low = features.fLowHz > 0 ? formatFrequency(features.fLowHz) : '低于扫频下限';
  const high = features.fHighHz > 0 ? formatFrequency(features.fHighHz) : '高于扫频上限';
  return [
    `RIN ${formatResistance(features.rinOhm)}`,
    `ROUT ${formatResistance(features.routOhm)}`,
    `中频 ${formatDb(features.gainMidDb)}`,
    `低频滚降 ${features.lowShapeDb.toFixed(2)} dB`,
    `高频跌落 ${features.hfDroopDb.toFixed(2)} dB`,
    `fL ${low}`,
    `fH ${high}`,
  ].join(' · ');
}

/** 主结果（板载 @FAULT 或本机诊断）。 */
function showFaultResult(
  code: FaultCode,
  confidence: number,
  runnerUp: FaultCode,
  runnerUpConfidence: number,
  metrics: string,
  source: string,
): void {
  const state = faultState(code);
  ui.setFaultResult({
    state,
    codeText: `${faultLabelZh(code)}（${code}）`,
    confidenceText: runnerUpConfidence > 0
      ? `置信度 ${confidence}% · 次优 ${faultLabelZh(runnerUp)} ${runnerUpConfidence}%`
      : `置信度 ${confidence}%`,
    advice: faultAdviceZh(code),
    metrics,
    source,
  });
  ui.appendLog(
    state === 'fault' ? 'warn' : 'ok',
    `${source}诊断：${faultLabelZh(code)}（${code}，${confidence}%）`,
  );
}

function showBoardFault(message: Extract<ControlMessage, { kind: 'fault' }>): void {
  lastRinOhm = message.rinOhm;
  lastRoutOhm = message.routOhm;
  ui.updateResistance(lastRinOhm, lastRoutOhm);
  const code = faultCodeOf(message.code);
  const runnerUp = faultCodeOf(message.runnerUp);
  showFaultResult(
    code,
    message.confidence,
    runnerUp,
    message.runnerUpConfidence,
    faultMetricsText({
      rinOhm: message.rinOhm,
      routOhm: message.routOhm,
      gainMidDb: message.gainMidDb,
      lowShapeDb: message.lowShapeDb,
      hfDroopDb: message.hfDroopDb,
      fLowHz: message.fLowHz,
      fHighHz: message.fHighHz,
    }),
    '板载',
  );
}

/** 用当前扫频 + 最近一次 R/O 在上位机独立复核。 */
function runLocalFaultDiagnosis(quiet = false): FaultResult | null {
  if (lastSweepResult === null) {
    if (!quiet) {
      ui.setFaultStatus('需要一次完整扫频；先点“启动扫频 S”或板载长按 KEY1', 'warn');
    }
    ui.setFaultLocal('没有扫频数据', 'warn');
    return null;
  }

  if (!sweepComplete || lastSweepResult.points.every(p => p.inputVppMv === 0)) {
    ui.setFaultLocal('扫频不完整或输入全部显示为零，暂停自动分类，请核对原始数据。', 'warn');
    return null;
  }
  const result = diagnoseFault(
    {
      rinOhm: lastRinOhm,
      routOhm: lastRoutOhm,
      points: lastSweepResult.points,
    },
    faultBaseline,
  );
  if (result === null) {
    if (!quiet) {
      ui.setFaultStatus('扫频点不足或增益全非法，无法诊断', 'warn');
    }
    ui.setFaultLocal('扫频点不足', 'warn');
    return null;
  }

  const state = faultState(result.code);
  ui.setFaultLocal(
    `${faultLabelZh(result.code)}（${result.code}，${result.confidence}%）`,
    state === 'fault' ? 'warn' : 'ok',
  );
  if (!quiet) {
    showFaultResult(
      result.code,
      result.confidence,
      result.runnerUp,
      result.runnerUpConfidence,
      faultMetricsText(result.features),
      '主机',
    );
    if (lastRinOhm <= 0 || lastRoutOhm <= 0) {
      ui.setFaultStatus(lastRinOhm <= 0 ? '缺少有效 RIN，无法确认故障' : 'ROUT 无有效结果，依据 RIN 和扫频复核', 'warn');
    }
  }
  return result;
}

function handleFaultRun(): void {
  if (!demoMode && !serial.isConnected) {
    runLocalFaultDiagnosis();
    return;
  }

  ui.setFaultStatus('板载诊断中：RIN → ROUT → 快扫（约 1 s）…', 'info');
  void sendCommand('F');
}

function handleFaultBaseline(): void {
  const result = runLocalFaultDiagnosis(true);
  if (result === null) {
    ui.setFaultStatus('需要一次完整扫频才能记录基线', 'warn');
    return;
  }
  if (result.code !== 'NONE') {
    ui.setFaultStatus(
      `当前不是正常态（${faultLabelZh(result.code)}），未记录基线`,
      'warn',
    );
    return;
  }
  faultBaseline = result.features;
  ui.setFaultStatus('已记录正常基线；后续 C3 开路/翻倍按相对变化判断', 'ok');
  ui.appendLog('ok', '已记录正常基线（仅本次页面会话）');
}

function handleControlMessage(message: ControlMessage): void {
  switch (message.kind) {
    case 'ok':
      ui.setCommandStatus(
        `设备确认 ${message.command.length > 0 ? message.command : 'OK'}`,
        'ok',
      );
      break;

    case 'error': {
      const key = message.code.toUpperCase();
      const hint = ERROR_HINTS[key] ?? '设备返回错误';
      ui.setCommandStatus(`${message.code}：${hint}`, 'error');
      ui.appendLog('error', `设备错误 ${message.code}（${hint}）`);
      break;
    }

    case 'status': {
      lastDeviceState = message.state;
      if (activeCapture) {
        lastRinOhm = activeCapture.rinOhm;
        lastRoutOhm = activeCapture.routOhm;
      } else if (!ignoreCachedResistance) {
        lastRinOhm = message.rinOhm;
        lastRoutOhm = message.routOhm;
      } else if (message.state === 'REPORT' || message.state === 'ERROR') {
        if (message.mode === 'RIN') lastRinOhm = message.state === 'ERROR' ? 0 : message.rinOhm;
        if (message.mode === 'ROUT') lastRoutOhm = message.state === 'ERROR' ? 0 : message.routOhm;
      }
      sweepTarget = message.target;
      ui.setDeviceState(message.state, message.mode);
      ui.setSweepProgress(message.points, message.target);
      ui.updateResistance(lastRinOhm, lastRoutOhm);
      if (message.cutoffHz > 0 && lastSweepResult === null) {
        ui.updateCutoff(message.cutoffHz);
      }

      // 老固件没有这些字段（全 0），保留表单里用户刚输入的值。
      if (
        !sweepFormEdited &&
        message.fMinHz > 0 &&
        message.fMaxHz > 0 &&
        message.configPoints > 0 &&
        message.settleMs > 0
      ) {
        const config: SweepConfig = {
          fMinHz: message.fMinHz,
          fMaxHz: message.fMaxHz,
          points: message.configPoints,
          settleMs: message.settleMs,
        };
        const preset = matchSweepPreset(config);
        ui.setSweepConfig(config, preset === null ? null : preset.id);
        updateSweepEstimate(config);
      }
      if (message.doubleClickMs > 0) {
        ui.setDoubleClickMs(message.doubleClickMs);
        ui.setClickTestPad('idle', 0, message.doubleClickMs);
      }
      clickTestActive = message.clickTest;
      ui.setClickTestActive(clickTestActive);

      /* 设备状态是持续扫频的权威来源：停止后 loop=0，重连/换固件时也能复位。 */
      if (message.continuous !== continuousSweep) {
        continuousSweep = message.continuous;
        if (!continuousSweep) {
          continuousSweepCount = 0;
        }
        ui.setContinuousSweep(continuousSweep);
      }

      const errorCode = message.error.trim().toUpperCase();
      if (errorCode.length > 0 && errorCode !== 'NONE') {
        const hint = ERROR_HINTS[errorCode] ?? '设备返回错误';
        ui.setCommandStatus(`${errorCode}：${hint}`, 'error');
        if (lastDeviceError !== errorCode) {
          ui.appendLog('error', `设备状态 ${message.state}：${errorCode}（${hint}）`);
        }
      } else if (lastDeviceError !== 'NONE') {
        ui.setCommandStatus('设备错误已清除', 'ok');
        ui.appendLog('ok', '设备状态恢复正常');
      }
      lastDeviceError = errorCode.length > 0 ? errorCode : 'NONE';
      break;
    }

    case 'click':
      ui.setClickTestDevice(message);
      ui.appendLog(
        message.pass ? 'ok' : 'info',
        message.first
          ? `板载短按 #${message.count}：等待第二下（窗口 ${message.thresholdMs} ms）`
          : `板载短按 #${message.count}：间隔 ${message.intervalMs} ms / 窗口 ${message.thresholdMs} ms → ${message.pass ? '通过' : '太慢'}`,
      );
      break;

    case 'fault':
      showBoardFault(message);
      break;

    case 'version':
      firmwareVersion = message.version;
      ui.setFirmwareVersion(message.version);
      break;

    case 'unknown':
      break;
  }
}

function logIgnoredLine(line: string): void {
  const shown = line.length > 120 ? `${line.slice(0, 120)}…` : line;
  ui.appendLog('warn', `忽略无法解析的行：${shown}`);
}

function armSweepIdleTimer(): void {
  clearSweepIdleTimer();
  sweepIdleTimer = setTimeout(() => {
    sweepIdleTimer = null;
    const event = router.finishSweep();
    if (event !== null) {
      handleRoutingEvent(event);
    }
  }, DEFAULT_SWEEP_IDLE_MS);
}

function clearSweepIdleTimer(): void {
  if (sweepIdleTimer !== null) {
    clearTimeout(sweepIdleTimer);
    sweepIdleTimer = null;
  }
}

function updateWaveformView(
  frame: WaveformFrame,
  viewOverride: {
    config: AnalysisConfig;
    meta: string;
    samplesPerFrame: number;
  } | null = null,
): void {
  lastFrame = frame;
  waveformViewOverride = viewOverride;
  const config = viewOverride?.config ?? analysisConfig;
  const analysis = analyzeWaveform(frame.samples, config);
  lastAnalysis = analysis;

  const time = waveformTimeAxis(frame.samples.length);
  const ch1Mv = new Array<number>(frame.samples.length);
  const ch2Mv = new Array<number>(frame.samples.length);

  for (let index = 0; index < frame.samples.length; index += 1) {
    ch1Mv[index] = analysis.ch1Volts[index] * 1000;
    ch2Mv[index] = analysis.ch2Volts[index] * 1000;
  }

  waveformPlot.setWaveform(time, ch1Mv, ch2Mv);
  ui.updateWaveformStats(analysis);
  const warning = waveformWarning(frame.samples);
  ui.waveQuality.textContent = warning;
  if (warning) ui.phaseDiff.textContent = '贴轨，无法判相';
  ui.setWaveformMeta(
    viewOverride?.meta ??
      `帧 #${frame.seq} · ${frame.samples.length} 点 · ${(frame.samples.length * 0.0025).toFixed(3)} ms`,
  );
}

function refreshWaveformAnalysis(): void {
  if (lastFrame !== null) {
    updateWaveformView(lastFrame, waveformViewOverride);
  }
}

function restoreCompletedSweepUi(): void {
  currentSweepPoints = [];
  sweepInProgress = false;

  if (lastSweepResult === null) {
    sweepTarget = 0;
    ui.resetSweep();
    bodePlot.clear();
    return;
  }

  sweepTarget = lastSweepResult.points.length;
  ui.renderSweepPoints(lastSweepResult.points);
  ui.updateSweepSummary(lastSweepResult);
  ui.setSweepProgress(lastSweepResult.points.length, lastSweepResult.points.length);
  bodePlot.setSweep(lastSweepResult.points, lastSweepResult.midGainDb);
}

/** 断开或重置时清空电阻结果，避免下次连接看到上一次设备的数据。 */
function resetResistanceState(): void {
  lastDeviceError = 'NONE';
  lastRinOhm = 0;
  lastRoutOhm = 0;
  ui.resetResistance();
}

/** 串口断开后按键测试状态已不可信，回到主机侧待测状态。 */
function resetClickTestUi(): void {
  clickTestActive = false;
  hostClickLastMs = null;
  ui.setClickTestActive(false);
  ui.setClickTestPad('idle', 0, ui.readDoubleClickMs());
}

function handleSerialStatus(status: SerialStatus): void {
  if (demoMode) {
    return;
  }
  ui.setConnectionState(status.state, status.message);
  if (status.state === 'error') {
    ui.appendLog('error', status.message);
  }
}

function handleUnexpectedDisconnect(reason: string): void {
  if (demoMode) {
    return;
  }

  clearSweepIdleTimer();
  cancelCapture();
  commandQueue.cancelAll('串口已断开');
  router.reset();
  lineSplitter.reset();
  continuousSweep = false;
  continuousSweepCount = 0;
  ui.setContinuousSweep(false);
  restoreCompletedSweepUi();
  resetResistanceState();
  resetClickTestUi();
  faultBaseline = null;
  ui.resetFault();

  ui.setConnectionState('error', reason);
  ui.setCommandStatus(reason, 'error');
  ui.setDdsHoldStatus('串口已断开', 'warn');
  ui.appendLog('error', reason);

  void serial.close().catch((error: unknown) => {
    ui.appendLog('warn', `清理串口失败：${describeError(error)}`);
  });
}

function prepareForNewSession(): void {
  importedSource = '';
  importedDemo = false;
  sweepComplete = true;
  clearSweepIdleTimer();
  cancelCapture();
  commandQueue.cancelAll('新会话');
  router = new ProtocolRouter({ samplesPerFrame });
  lineSplitter.reset();

  samplesReceived = 0;
  waveformCount = 0;
  sweepTarget = 0;
  lastFrame = null;
  lastAnalysis = null;
  waveformViewOverride = null;
  lastSweepResult = null;
  currentSweepPoints = [];
  sweepInProgress = false;
  continuousSweep = false;
  continuousSweepCount = 0;
  ui.setContinuousSweep(false);
  ignoreCachedResistance = false;
  firmwareVersion = 'unknown';
  lastDeviceState = 'UNKNOWN';
  lastDeviceError = 'NONE';
  lastRinOhm = 0;
  lastRoutOhm = 0;
  clickTestActive = false;
  hostClickLastMs = null;
  faultBaseline = null;

  ui.resetCounters();
  ui.resetFault();
  ui.resetWaveform();
  ui.resetSweep();
  ui.setDeviceState('UNKNOWN');
  ui.setFirmwareVersion('—');
  sweepFormEdited = false;
  ui.setSweepConfig(DEFAULT_SWEEP_CONFIG, 'standard');
  updateSweepEstimate(DEFAULT_SWEEP_CONFIG);
  ui.setDoubleClickMs(450);
  ui.setClickTestActive(false);
  ui.setClickTestPad('idle', 0, 450);
  ui.setDdsHoldStatus('串口连接中…', 'info');
  waveformPlot.clear();
  bodePlot.clear();
}

async function refreshPorts(): Promise<void> {
  if (!SerialConnection.isSupported()) {
    return;
  }

  try {
    grantedPorts = await SerialConnection.getPorts();
    ui.setPorts(
      grantedPorts.map((port, index) => ({
        value: `port:${index}`,
        label: `${describePort(port)} · 已授权 ${index + 1}`,
      })),
    );
  } catch (error) {
    ui.appendLog('warn', `读取已授权串口失败：${describeError(error)}`);
  }
}

async function openPort(port: SerialPort): Promise<void> {
  if (demoMode) {
    return;
  }

  connecting = true;
  ui.setConnectionState('connecting', `正在连接 ${describePort(port)}…`);

  try {
    prepareForNewSession();
    await serial.open(port);
    connecting = false;

    ui.setConnectionState('connected', `已连接 ${describePort(port)}`);
    ui.setCommandStatus('已连接，正在查询固件与状态', 'info');
    ui.setDdsHoldStatus('就绪：设置频率/幅度后点“保持输出”', 'info');
    ui.appendLog('ok', `串口已连接：${describePort(port)}`);

    void sendCommand('V');
    void sendCommand('?');
    await refreshPorts();
  } catch (error) {
    const message = describeError(error);
    ui.setConnectionState('error', `连接失败：${message}`);
    ui.setCommandStatus('连接失败', 'error');
    ui.appendLog('error', `连接失败：${message}`);
  } finally {
    connecting = false;
  }
}

async function handleConnectClick(): Promise<void> {
  if (demoMode || connecting) {
    return;
  }

  const selected = ui.portSelect.value;

  try {
    let port: SerialPort | null = null;

    if (selected.startsWith('port:')) {
      const index = Number.parseInt(selected.slice('port:'.length), 10);
      port = grantedPorts[index] ?? null;
      if (port === null) {
        ui.appendLog('warn', '串口列表已变化，请重新选择');
        await refreshPorts();
        return;
      }
    } else {
      port = await serial.requestPort(true);
    }

    if (port === null) {
      ui.setCommandStatus('已取消串口选择', 'info');
      ui.appendLog('info', '已取消串口选择');
      return;
    }

    await openPort(port);
  } catch (error) {
    const message = describeError(error);
    ui.setConnectionState('error', `选择串口失败：${message}`);
    ui.setCommandStatus('选择串口失败', 'error');
    ui.appendLog('error', message);
    if (selected === 'prompt') {
      ui.appendLog('info', '可以点击“其他串口…”以无过滤方式重新选择。');
    }
  }
}

async function handleConnectOtherClick(): Promise<void> {
  if (demoMode || connecting) {
    return;
  }

  try {
    const port = await serial.requestPort(false);
    if (port === null) {
      ui.setCommandStatus('已取消串口选择', 'info');
      ui.appendLog('info', '已取消串口选择');
      return;
    }
    await openPort(port);
  } catch (error) {
    const message = describeError(error);
    ui.setConnectionState('error', `选择串口失败：${message}`);
    ui.setCommandStatus('选择串口失败', 'error');
    ui.appendLog('error', message);
  }
}

async function closePort(reason: string): Promise<void> {
  if (disconnecting) {
    return;
  }

  disconnecting = true;
  clearSweepIdleTimer();
  cancelCapture();
  commandQueue.cancelAll(reason);

  try {
    await serial.close();
  } catch (error) {
    ui.appendLog('warn', `关闭串口失败：${describeError(error)}`);
  }

  router.reset();
  lineSplitter.reset();
  continuousSweep = false;
  continuousSweepCount = 0;
  ui.setContinuousSweep(false);
  restoreCompletedSweepUi();
  resetResistanceState();
  resetClickTestUi();
  faultBaseline = null;
  ui.resetFault();

  ui.setConnectionState('idle', '未连接');
  ui.setCommandStatus(reason, 'info');
  ui.setDdsHoldStatus('等待连接', 'info');
  ui.appendLog('info', reason);
  disconnecting = false;
}

async function handleDisconnectClick(): Promise<void> {
  await closePort('用户断开串口');
}

const invalidTimers = new WeakMap<
  HTMLInputElement,
  ReturnType<typeof setTimeout>
>();

function markInputInvalid(input: HTMLInputElement): void {
  input.classList.add('invalid');
  const previous = invalidTimers.get(input);
  if (previous !== undefined) {
    clearTimeout(previous);
  }
  const timer = setTimeout(() => {
    input.classList.remove('invalid');
    invalidTimers.delete(input);
  }, 1600);
  invalidTimers.set(input, timer);
}

function clearInputInvalid(input: HTMLInputElement): void {
  const timer = invalidTimers.get(input);
  if (timer !== undefined) {
    clearTimeout(timer);
    invalidTimers.delete(input);
  }
  input.classList.remove('invalid');
}

function parseNumberInput(
  input: HTMLInputElement,
  label: string,
  min: number,
  max: number,
  integer: boolean,
  fallback: number,
): number | null {
  const value = Number(input.value);
  const invalid =
    input.value.trim().length === 0 ||
    !Number.isFinite(value) ||
    value < min ||
    value > max ||
    (integer && !Number.isInteger(value));

  if (invalid) {
    markInputInvalid(input);
    input.value = String(fallback);
    const range = `${min} ≤ 值 ≤ ${max}`;
    const suffix = integer ? '，且必须是整数' : '';
    ui.appendLog('error', `${label} 范围非法：需要 ${range}${suffix}`);
    return null;
  }

  clearInputInvalid(input);
  return value;
}

function handleVrefChange(): void {
  const value = parseNumberInput(ui.vrefInput, 'VREF', 0.1, 10, false, analysisConfig.vref);
  if (value === null) {
    return;
  }
  analysisConfig.vref = value;
  ui.setCommandStatus(`VREF = ${value.toFixed(3)} V`, 'info');
  ui.appendLog('info', `VREF 已更新为 ${value.toFixed(3)} V`);
  refreshWaveformAnalysis();
}

function handleFrontendScaleChange(): void {
  const value = parseNumberInput(
    ui.frontendScaleInput,
    '前端系数',
    0.01,
    1000,
    false,
    analysisConfig.frontendScale,
  );
  if (value === null) {
    return;
  }
  analysisConfig.frontendScale = value;
  ui.setCommandStatus(`前端系数 = ${value}`, 'info');
  ui.appendLog('info', `前端系数已更新为 ${value}`);
  refreshWaveformAnalysis();
}

function handleSamplesPerFrameChange(): void {
  const value = parseNumberInput(
    ui.samplesPerFrameInput,
    '每帧点数',
    2,
    20000,
    true,
    samplesPerFrame,
  );
  if (value === null) {
    return;
  }

  samplesPerFrame = value;
  router = new ProtocolRouter({ samplesPerFrame });
  clearSweepIdleTimer();
  currentSweepPoints = [];
  sweepInProgress = false;
  restoreCompletedSweepUi();
  ui.appendLog('info', `每帧点数已改为 ${value}，后续波形按新帧长拼帧`);
}

function updateSweepEstimate(config: SweepConfig): void {
  const error = validateSweepConfig(config);
  if (error !== null) {
    ui.setSweepEstimate(`参数非法：${error}`);
    ui.sweepEstimate.dataset.state = 'error';
    return;
  }
  ui.setSweepEstimate(
    `预计约 ${(estimateSweepMs(config) / 1000).toFixed(1)} s（${config.points} 点，含每点约 25 ms 固定开销）`,
  );
  ui.sweepEstimate.dataset.state = 'ok';
}

function syncSweepFormFromPreset(): void {
  const id = ui.sweepPresetSelect.value;
  if (id === 'custom') {
    return;
  }
  const preset = SWEEP_PRESETS.find((entry) => entry.id === id);
  if (preset === undefined) {
    return;
  }
  ui.setSweepConfig(preset.config, preset.id);
  updateSweepEstimate(preset.config);
}

function handleSweepPresetChange(): void {
  sweepFormEdited = true;
  syncSweepFormFromPreset();
}

function handleSweepInputChange(): void {
  sweepFormEdited = true;
  const config = ui.readSweepInputs();
  const preset = matchSweepPreset(config);
  ui.sweepPresetSelect.value = preset === null ? 'custom' : preset.id;
  updateSweepEstimate(config);
}

async function handleSweepApply(): Promise<boolean> {
  const config = ui.readSweepInputs();
  const error = validateSweepConfig(config);
  if (error !== null) {
    ui.setSweepEstimate(`参数非法：${error}`);
    ui.sweepEstimate.dataset.state = 'error';
    markInputInvalid(ui.sweepPointsInput);
    ui.appendLog('error', `扫频参数未下发：${error}`);
    ui.setCommandStatus('扫频参数非法', 'error');
    return false;
  }

  const request = sweepConfigCommand(config);
  if (!(await sendCommand(request))) return false;
  if (request !== sweepConfigCommand(ui.readSweepInputs())) return false;
  sweepFormEdited = false;
  return true;
}

function handleDoubleClickChange(): void {
  ui.setClickTestPad('idle', 0, ui.readDoubleClickMs());
}

async function handleDoubleClickApply(): Promise<void> {
  const ms = ui.readDoubleClickMs();
  if (!Number.isFinite(ms) || ms <= 0) {
    ui.setCommandStatus('双击窗口非法', 'error');
    return;
  }
  await sendCommand(doubleClickCommand(ms));
}

async function handleClickTestToggle(): Promise<void> {
  const next = !clickTestActive;
  await sendCommand(clickTestCommand(next));
}

function handleClickTestPad(): void {
  const now = Date.now();
  const threshold = ui.readDoubleClickMs();

  // 演示模式下把同一批点击喂给虚拟设备，板载 @CLICK 面板也会同步响应。
  if (demoMode) {
    demoDevice.simulateKeyPress();
  }

  if (hostClickLastMs !== null && now - hostClickLastMs <= 2000) {
    const interval = now - hostClickLastMs;
    hostClickLastMs = null;
    const pass = interval <= threshold;
    ui.setClickTestPad(pass ? 'pass' : 'fail', interval, threshold);
    ui.appendLog(
      pass ? 'ok' : 'info',
      `主机双击测试：间隔 ${interval} ms / 窗口 ${threshold} ms → ${pass ? '通过' : '太慢'}`,
    );
    return;
  }

  hostClickLastMs = now;
  ui.setClickTestPad('wait', 0, threshold);
}

/** 与实板使用相同流程，收到波形及两项电阻后才开始扫频。 */
async function runDemoSession(): Promise<void> {
  if (!(await sendCommand('V')) || !demoMode) return;
  if (!(await sendCommand('?')) || !demoMode) return;
  if (!(await captureWaveform()) || !demoMode) return;
  await sendCommand('S');
}

async function handleDemoToggle(): Promise<void> {
  if (demoBusy) {
    return;
  }

  demoBusy = true;
  const enabled = ui.demoToggle.checked;

  try {
    if (enabled) {
      if (serial.isConnected) {
        await closePort('切换到演示模式');
      }

      demoMode = true;
      prepareForNewSession();
      demoDevice.reset();
      ui.setDemoMode(true);
      ui.setConnectionState('demo', '演示模式（虚拟 2019D）');
      ui.setCommandStatus('演示模式：全部按钮与命令可用', 'info');
      ui.appendLog(
        'info',
        '演示模式已开启。虚拟设备模拟正常电路，扫频或诊断后显示本次计算的截止频率。',
      );
      ui.appendLog(
        'info',
        '波形按 ADC 侧生成（默认 3.0 V 参考、1.50 V 中点偏置）；扫频点按 DUT 侧 5.1 mV / 805 mV 上报',
      );
      ui.appendLog(
        'info',
        '正在自动执行一次理想测量：V → ? → K+C → R → O → S；之后可随时点按钮重复',
      );
      void runDemoSession();
    } else {
      demoMode = false;
      demoDevice.dispose();
      prepareForNewSession();
      ui.setDemoMode(false);
      ui.setConnectionState('idle', '未连接');
      ui.setCommandStatus('已退出演示模式', 'info');
      ui.appendLog('info', '已退出演示模式，数据已清空');
    }
  } finally {
    demoBusy = false;
    ui.setDemoMode(demoMode);
  }
}

async function sendCommand(command: Command): Promise<boolean> {
  if (activeCapture) {
    if (command !== 'A') {
      ui.setCommandStatus('单次采集中，按 A 可中止', 'warn');
      return false;
    }
    cancelCapture();
  }
  if (!demoMode && !serial.isConnected) {
    ui.setCommandStatus('串口未连接', 'warn');
    ui.appendLog('warn', `无法发送 ${command}：串口未连接`);
    return false;
  }

  if ((command === 'S' || command === 'L') && sweepFormEdited) {
    if (!(await handleSweepApply())) return false;
  }
  pendingCommands += 1;
  ui.setCommandsBusy(true);
  const label = commandLabel(command);
  ui.setCommandStatus(`发送 ${label}…`, 'info');
  ui.appendLog('tx', `→ ${command}`);

  try {
    const result = await commandQueue.send(command);

    if (result.ok) {
      ui.setCommandStatus(`${label} 成功`, 'ok');
      ui.appendLog('ok', `${label} 成功：${result.message.raw}`);

      if (command === 'T 1' || command === 'T 0') {
        clickTestActive = command === 'T 1';
        ui.setClickTestActive(clickTestActive);
      }

      if (command === 'L') {
        continuousSweep = true;
        continuousSweepCount = 0;
        ui.setContinuousSweep(true);
        ui.setCommandStatus('持续扫频中：按“停止”或 A 结束', 'info');
      } else if (command === 'A') {
        continuousSweep = false;
        continuousSweepCount = 0;
        ui.setContinuousSweep(false);
      } else if (command === 'S' || command === 'R' || command === 'O' || command === 'F') {
        continuousSweep = false;
        continuousSweepCount = 0;
        ui.setContinuousSweep(false);
      }

      // 启动扫频或电阻测量后立即查一次状态，拿 target 与测量结果；
      // 设备进入 REPORT/ERROR 时也会主动发 @STATUS，这里再查一次兜底。
      if (command === 'S' || command === 'L' || command === 'R' || command === 'O') {
        void sendCommand('?');
      }
      return true;
    } else {
      if (command.startsWith('W ') && result.message?.kind === 'error' &&
          result.message.code === 'RANGE' && ui.readSweepInputs().fMaxHz > 100000) {
        ui.cutoffDetail.textContent = '设备拒绝扫频参数，未开始新扫频。请核对板上固件是否支持扩频。';
      }
      const raw = result.message === undefined ? '' : `（${result.message.raw}）`;
      ui.setCommandStatus(`${label} 失败：${result.error}`, 'error');
      ui.appendLog('error', `${label} 失败：${result.error}${raw}`);
      if (command === 'F') {
        ui.appendLog('warn', '固件不支持 F 或诊断启动失败，改用当前数据在本机诊断');
        void runLocalFaultDiagnosis();
      }
      return false;
    }
  } catch (error) {
    const message = describeError(error);
    ui.setCommandStatus(`${label} 失败`, 'error');
    ui.appendLog('error', `${label} 失败：${message}`);
    return false;
  } finally {
    pendingCommands = Math.max(0, pendingCommands - 1);
    ui.setCommandsBusy(pendingCommands > 0);
  }
}

function cancelCapture(): void {
  if (!activeCapture) return;
  activeCapture.cancel();
  activeCapture = null;
  ui.samplesPerFrameInput.disabled = false;
  ui.setCommandsBusy(pendingCommands > 0);
}

/** 单次采集与 DDS 调试面板的裸 C 分开，避免改写调试频率或意外切换负载。 */
async function captureWaveform(): Promise<boolean> {
  if (activeCapture || pendingCommands || continuousSweep || sweepInProgress) {
    ui.setCommandStatus('设备忙，等待完成或按 A 中止', 'warn');
    return false;
  }
  if (!demoMode && !serial.isConnected) {
    ui.setCommandStatus('串口未连接', 'warn');
    return false;
  }

  const capture = new SingleCapture();
  activeCapture = capture;
  ignoreCachedResistance = true;
  ui.setCommandsBusy(true);
  ui.cmdAButton.disabled = false;
  ui.samplesPerFrameInput.disabled = true;
  resetResistanceState();
  try {
    await capture.run((command) => {
      ui.setCommandStatus(`单次采集：发送 ${commandLabel(command)}…`, 'info');
      ui.appendLog('tx', `→ ${command}`);
      return commandQueue.send(command);
    });
    if (activeCapture !== capture) return false;
    if (ui.waveQuality.textContent) {
      ui.setCommandStatus('已收到波形和电阻。波形贴轨，请复核电阻读数', 'warn');
    } else {
      ui.setCommandStatus('单次采集完成：波形、输入电阻、输出电阻', 'ok');
    }
    ui.appendLog('ok', `单次采集完成：Rin ${formatResistance(capture.rinOhm)}，Rout ${formatResistance(capture.routOhm)}`);
    return true;
  } catch (error) {
    if (activeCapture !== capture) return false;
    const message = describeError(error);
    const reason = message.includes('SIGNAL') ? `${message}：${ERROR_HINTS.SIGNAL}` : message;
    // 失去帧或状态应答时，设备可能仍在输出激励或切换负载。
    if (error instanceof CaptureTimeout) await sendCommand('A');
    ui.setCommandStatus(reason, 'error');
    ui.appendLog('error', reason);
    return false;
  } finally {
    if (activeCapture === capture) cancelCapture();
  }
}

/** 读取并校验 DDS 单点测试的频率/ASF。 */
function readDdsHoldInputs(): { freqHz: number; asf: number } | null {
  const { freqHz, asf } = ui.readDdsHoldInputs();
  const freqValid =
    Number.isInteger(freqHz) && freqHz >= 1 && freqHz <= DDS_MAX_FREQ_HZ;
  const asfValid =
    Number.isInteger(asf) && asf >= 0 && asf <= DDS_MAX_ASF;

  ui.ddsHoldFreqInput.classList.toggle('invalid', !freqValid);
  ui.ddsHoldAsfInput.classList.toggle('invalid', !asfValid);

  if (!freqValid || !asfValid) {
    ui.setDdsHoldStatus(
      `频率需为 1–${DDS_MAX_FREQ_HZ} Hz 的整数，ASF 需为 0–${DDS_MAX_ASF} 的整数`,
      'error',
    );
    return null;
  }
  return { freqHz, asf };
}

/**
 * DDS 单点测试：K 保持 AD9959 CH0/CH1，可选再发 C 采 ADC CH1/ADC CH2 波形。
 *
 * AD9959 CH0 没有接到 ADC，所以固件/上位机只能确认 K 被接受并采到
 * ADC CH1/ADC CH2；AD9959 CH0 的 1 kHz、幅度和 80 MHz 分量仍需示波器人工确认。
 */
async function handleDdsHold(mode: 'send' | 'capture' | 'off'): Promise<void> {
  if (mode === 'off') {
    const ok = await sendCommand('K 1000 0');
    if (ok) {
      ui.setDdsHoldStatus('AD9959 CH0/CH1 已关闭（K 1000 0）', 'ok');
      ui.appendLog('ok', 'AD9959 CH0/CH1 已关闭；后续 S/L/R/O/F 也会覆盖输出');
    } else {
      ui.setDdsHoldStatus('关闭 AD9959 CH0/CH1 失败，查看上方命令状态', 'error');
    }
    return;
  }

  const inputs = readDdsHoldInputs();
  if (inputs === null) {
    return;
  }

  const command = `K ${inputs.freqHz} ${inputs.asf}` as Command;
  const ok = await sendCommand(command);
  if (!ok) {
    ui.setDdsHoldStatus(
      `K ${inputs.freqHz} ${inputs.asf} 失败，查看上方命令状态`,
      'error',
    );
    return;
  }

  ui.setDdsHoldStatus(
    `AD9959 CH0/CH1 保持 ${inputs.freqHz} Hz / ASF ${inputs.asf}；请用示波器确认 AD9959 CH0`,
    'ok',
  );
  ui.appendLog(
    'info',
    `AD9959 CH0/CH1 保持 ${inputs.freqHz} Hz / ASF ${inputs.asf}：1 kHz 约 0.1–0.2 Vpp，10 kHz 应明显更大`,
  );

  if (mode === 'capture') {
    const captured = await sendCommand('C');
    if (captured) {
      ui.setDdsHoldStatus(
        `AD9959 CH0/CH1 ${inputs.freqHz} Hz / ASF ${inputs.asf} 已保持；ADC CH1/ADC CH2 波形已采集`,
        'ok',
      );
      ui.appendLog('info', '已采集 ADC CH1/ADC CH2 波形；AD9959 CH0 本身仍需示波器确认');
    }
  }
}

function downloadText(filename: string, content: string, mime: string): void {
  downloadBlob(filename, new Blob([content], { type: mime }));
}

function downloadBlob(filename: string, blob: Blob): void {
  const url = URL.createObjectURL(blob);
  const anchor = document.createElement('a');
  anchor.href = url;
  anchor.download = filename;
  document.body.append(anchor);
  anchor.click();
  anchor.remove();
  setTimeout(() => {
    URL.revokeObjectURL(url);
  }, 1000);
}

function fileStamp(): string {
  return new Date().toISOString().replace(/[:.]/gu, '-');
}

function getWaveformCsv(): string | null {
  if (lastFrame === null) {
    return null;
  }

  const analysis =
    lastAnalysis ?? analyzeWaveform(lastFrame.samples, analysisConfig);
  const lines = ['index,time_ms,ch1_code,ch2_code,ch1_mv,ch2_mv'];

  for (let index = 0; index < lastFrame.samples.length; index += 1) {
    const sample = lastFrame.samples[index];
    const ch1Mv = analysis.ch1Volts[index] * 1000;
    const ch2Mv = analysis.ch2Volts[index] * 1000;
    lines.push(
      [
        index,
        (index * 0.0025).toFixed(4),
        sample.ch1,
        sample.ch2,
        ch1Mv.toFixed(3),
        ch2Mv.toFixed(3),
      ].join(','),
    );
  }

  return `${lines.join('\r\n')}\r\n`;
}

function getSweepExportData(): SweepExportData | null {
  if (currentSweepPoints.length > 0) {
    const analysis = analyzeSweep(currentSweepPoints);
    return {
      points: currentSweepPoints.slice(),
      midGainDb: analysis.midGainDb,
      cutoffHz: analysis.cutoffHz,
      complete: false,
    };
  }

  if (lastSweepResult !== null) {
    return {
      points: lastSweepResult.points.slice(),
      midGainDb: lastSweepResult.midGainDb,
      cutoffHz: lastSweepResult.cutoffHz,
      complete: sweepComplete,
    };
  }

  return null;
}

function getSweepCsv(): string | null {
  const data = getSweepExportData();
  if (data === null) {
    return null;
  }

  const lines = [SWEEP_EXPORT_HEADER];

  for (const point of data.points) {
    const hostGainDb =
      point.inputVppMv > 0 && Number.isFinite(point.outputVppMv)
        ? 20 * Math.log10(point.outputVppMv / point.inputVppMv)
        : 0;
    lines.push(
      [
        point.freqHz,
        point.inputVppMv,
        point.outputVppMv,
        point.gainDb,
        point.phaseDeg,
        Number.isFinite(hostGainDb) ? hostGainDb.toFixed(3) : '',
        data.cutoffHz.toFixed(3),
      ].join(','),
    );
  }

  return `${lines.join('\r\n')}\r\n`;
}

function handleExportWaveform(): void {
  const csv = getWaveformCsv();
  if (csv === null) {
    ui.appendLog('warn', '没有波形数据可导出');
    ui.setCommandStatus('没有波形数据', 'warn');
    return;
  }

  const filename = `waveform-2019d-${fileStamp()}.csv`;
  downloadText(filename, csv, 'text/csv;charset=utf-8');
  ui.appendLog('ok', `已导出波形 CSV：${filename}`);
  ui.setCommandStatus('波形 CSV 已导出', 'ok');
}

function handleExportSweep(): void {
  const csv = getSweepCsv();
  if (csv === null) {
    ui.appendLog('warn', '没有扫频数据可导出');
    ui.setCommandStatus('没有扫频数据', 'warn');
    return;
  }

  const filename = `sweep-2019d-${fileStamp()}.csv`;
  downloadText(filename, csv, 'text/csv;charset=utf-8');
  ui.appendLog('ok', `已导出扫频 CSV：${filename}`);
  ui.setCommandStatus('扫频 CSV 已导出', 'ok');
}

function sessionSnapshot(): SessionSnapshot {
  const sweep = getSweepExportData();
  const waveformConfig = waveformViewOverride?.config ?? analysisConfig;
  return {
    exportedAt: new Date().toISOString(),
    demo: importedDemo || demoMode,
    source: importedSource || (demoMode ? '演示模式' : '浏览器串口'),
    protocol: '2019D USB CDC',
    config: {
      vref: waveformConfig.vref,
      frontendScale: waveformConfig.frontendScale,
      fullScale: waveformConfig.fullScale ?? 4096,
      samplesPerPeriod: waveformConfig.samplesPerPeriod ?? 400,
      samplesPerFrame: waveformViewOverride?.samplesPerFrame ?? samplesPerFrame,
      sweep: ui.readSweepInputs(),
      doubleClickMs: ui.readDoubleClickMs(),
    },
    firmwareVersion,
    deviceState: lastDeviceState,
    resistance: {
      rinOhm: lastRinOhm,
      routOhm: lastRoutOhm,
    },
    counters: {
      sampleLines: samplesReceived,
      waveformFrames: waveformCount,
      sweepPoints: sweep === null ? 0 : sweep.points.length,
    },
    waveform:
      lastFrame === null
        ? null
        : {
            seq: lastFrame.seq,
            receivedAt: lastFrame.receivedAt,
            samples: lastFrame.samples,
            analysis: lastAnalysis,
          },
    sweep:
      sweep === null
        ? null
        : {
            points: sweep.points,
            midGainDb: sweep.midGainDb,
            cutoffHz: sweep.cutoffHz,
            receivedAt: currentSweepPoints.length ? undefined : lastSweepResult?.receivedAt,
            complete: sweep.complete,
          },
  };
}

function handleExportZip(): void {
  const snapshot = sessionSnapshot();
  if (!snapshot.waveform && !snapshot.sweep && !snapshot.resistance.rinOhm && !snapshot.resistance.routOhm) {
    ui.setCommandStatus('请先采集或导入测量数据', 'warn');
    return;
  }
  try {
    const filename = `session-2019d-${fileStamp()}.zip`;
    downloadBlob(filename, new Blob([buildSessionZip(snapshot)], { type: 'application/zip' }));
    ui.setCommandStatus('会话 ZIP 已导出', 'ok');
    ui.appendLog('ok', `已导出排障报告 ${filename}`);
  } catch (error) {
    ui.setCommandStatus('ZIP 导出失败', 'error');
    ui.appendLog('error', describeError(error));
  }
}

function handleExportSession(): void {
  const snapshot = sessionSnapshot();
  const filename = `session-2019d-${fileStamp()}.json`;
  downloadText(
    filename,
    JSON.stringify(snapshot, null, 2),
    'application/json;charset=utf-8',
  );
  ui.appendLog('ok', `已导出会话 JSON：${filename}`);
  ui.setCommandStatus('会话 JSON 已导出', 'ok');
}

function formatImportClock(timestamp: number): string {
  return new Date(timestamp).toLocaleString('zh-CN', { hour12: false });
}

function applyImportedSweep(
  points: SweepPoint[],
  label: string,
  receivedAt: number,
): void {
  const analysis = analyzeSweep(points);
  const result: SweepResult = {
    seq: 0,
    receivedAt,
    points: points.slice(),
    midGainDb: analysis.midGainDb,
    cutoffHz: analysis.cutoffHz,
  };

  lastSweepResult = result;
  currentSweepPoints = [];
  sweepInProgress = false;
  sweepTarget = result.points.length;

  ui.renderSweepPoints(result.points);
  ui.updateSweepSummary(result);
  ui.setSweepMeta(
    `导入 ${label} · ${result.points.length} 点 · ${formatImportClock(receivedAt)}`,
  );
  ui.setSweepProgress(result.points.length, result.points.length);
  bodePlot.setSweep(result.points, result.midGainDb);
}

function clearImportedWaveform(reason: string): void {
  lastFrame = null;
  lastAnalysis = null;
  waveformViewOverride = null;
  waveformPlot.clear(reason);
  ui.resetWaveform();
}

function clearImportedSweep(reason: string): void {
  lastSweepResult = null;
  currentSweepPoints = [];
  sweepInProgress = false;
  sweepTarget = 0;
  ui.resetSweep();
  bodePlot.clear(reason);
}

async function handleImportSweepCsv(file: File): Promise<void> {
  try {
    const text = await file.text();
    const parsed = parseSweepCsvFile(text);
    if (!parsed.ok) {
      ui.appendLog('error', `导入扫频 CSV 失败：${parsed.error}`);
      ui.setCommandStatus('扫频 CSV 导入失败', 'error');
      return;
    }

    const { points, ignoredRows } = parsed.data;
    importedSource = '导入扫频 CSV，来源未核实';
    importedDemo = false;
    sweepComplete = ignoredRows === 0;
    resetResistanceState();
    clearImportedWaveform('导入的扫频 CSV 不含波形数据');
    samplesReceived = 0;
    waveformCount = 0;
    ui.updateSampleCount(samplesReceived);
    ui.updateWaveformCount(waveformCount);
    applyImportedSweep(
      points,
      file.name,
      file.lastModified > 0 ? file.lastModified : Date.now(),
    );
    faultBaseline = null;
    ui.resetFault();
    ui.setFaultStatus(
      '已导入扫频记录；断开串口后点“运行诊断”可在本机复核',
      'info',
    );
    ui.setFaultLocal('等待本机复核', 'info');

    const cutoff =
      lastSweepResult === null || lastSweepResult.cutoffHz <= 0
        ? '未找到'
        : formatFrequency(lastSweepResult.cutoffHz);
    const ignored =
      ignoredRows > 0 ? `，跳过 ${ignoredRows} 行非法数据` : '';
    ui.appendLog(
      'ok',
      `已导入扫频 CSV：${file.name}（${points.length} 点${ignored}，−3 dB ${cutoff}）`,
    );
    ui.setCommandStatus(`已导入 ${points.length} 个扫频频点`, 'ok');
  } catch (error) {
    ui.appendLog('error', `读取扫频 CSV 失败：${describeError(error)}`);
    ui.setCommandStatus('读取扫频 CSV 失败', 'error');
  }
}

function applyImportedSession(session: ImportedSession, fileName: string): void {
  importedSource = '导入会话 JSON' + (session.exportedAt ? `（原导出时间 ${session.exportedAt}）` : '');
  importedDemo = session.demo;
  sweepComplete = session.sweep?.complete !== false;
  samplesReceived =
    session.waveform === null ? 0 : session.waveform.samples.length;
  waveformCount = session.waveform === null ? 0 : 1;
  ui.updateSampleCount(samplesReceived);
  ui.updateWaveformCount(waveformCount);

  if (session.waveform === null) {
    clearImportedWaveform('会话中没有波形数据');
  } else {
    const config = session.config ?? analysisConfig;
    updateWaveformView(session.waveform, {
      config,
      samplesPerFrame: session.samplesPerFrame ?? samplesPerFrame,
      meta: `导入 ${fileName} · ${session.waveform.samples.length} 点 · ${formatImportClock(session.waveform.receivedAt)}`,
    });
  }

  if (session.sweep === null) {
    clearImportedSweep('会话中没有扫频数据');
  } else {
    applyImportedSweep(
      session.sweep.points,
      fileName,
      session.sweep.receivedAt,
    );
  }

  lastRinOhm = session.resistance.rinOhm;
  lastRoutOhm = session.resistance.routOhm;
  ui.updateResistance(lastRinOhm, lastRoutOhm);

  firmwareVersion =
    session.firmwareVersion.length > 0 ? session.firmwareVersion : 'unknown';
  lastDeviceState =
    session.deviceState.length > 0 ? session.deviceState : 'IMPORTED';
  ui.setFirmwareVersion(
    session.firmwareVersion.length > 0
      ? `${session.firmwareVersion}（导入）`
      : '—',
  );
  ui.setDeviceState('IMPORTED');

  if (session.sweepConfig !== null) {
    const preset = matchSweepPreset(session.sweepConfig);
    ui.setSweepConfig(session.sweepConfig, preset === null ? null : preset.id);
    updateSweepEstimate(session.sweepConfig);
  }
  if (session.doubleClickMs !== null) {
    ui.setDoubleClickMs(session.doubleClickMs);
    ui.setClickTestPad('idle', 0, ui.readDoubleClickMs());
  }

  faultBaseline = null;
  ui.resetFault();
  ui.setFaultStatus(
    '已导入会话记录；断开串口后点“运行诊断”可在本机复核',
    'info',
  );
  ui.setFaultLocal('等待本机复核', 'info');

  const sweepCount = session.sweep === null ? 0 : session.sweep.points.length;
  ui.appendLog(
    'ok',
    `已导入会话 JSON：${fileName}（波形 ${session.waveform === null ? '无' : `${session.waveform.samples.length} 点`}，扫频 ${sweepCount} 点）`,
  );
  ui.setCommandStatus(`已导入会话 ${fileName}`, 'ok');

  if (session.exportedAt !== null) {
    ui.appendLog('info', `会话导出时间：${session.exportedAt}`);
  }
  if (session.demo) {
    ui.appendLog('info', '该会话记录来自演示模式（合成数据）');
  }
  if (session.deviceState.length > 0) {
    ui.appendLog('info', `会话记录里的设备状态：${session.deviceState}`);
  }
  if (
    session.samplesPerFrame !== null &&
    session.samplesPerFrame !== samplesPerFrame
  ) {
    ui.appendLog(
      'info',
      `会话每帧点数 ${session.samplesPerFrame} 与当前 ${samplesPerFrame} 不同；只影响记录本身，未改动串口分帧`,
    );
  }
  for (const warning of session.warnings) {
    ui.appendLog('warn', `导入提示：${warning}`);
  }
}

async function handleImportSessionJson(file: File): Promise<void> {
  try {
    const text = await file.text();
    const parsed = parseSessionFile(
      text,
      file.lastModified > 0 ? file.lastModified : Date.now(),
    );
    if (!parsed.ok) {
      ui.appendLog('error', `导入会话 JSON 失败：${parsed.error}`);
      ui.setCommandStatus('会话 JSON 导入失败', 'error');
      return;
    }

    applyImportedSession(parsed.session, file.name);
  } catch (error) {
    ui.appendLog('error', `读取会话 JSON 失败：${describeError(error)}`);
    ui.setCommandStatus('读取会话 JSON 失败', 'error');
  }
}

const KEY_COMMANDS: Readonly<Record<string, Command | undefined>> = {
  c: 'C',
  s: 'S',
  l: 'L',
  r: 'R',
  o: 'O',
  a: 'A',
  f: 'F',
  '?': '?',
  v: 'V',
};

function handleKeyDown(event: KeyboardEvent): void {
  if (
    event.defaultPrevented ||
    event.repeat ||
    event.ctrlKey ||
    event.metaKey ||
    event.altKey
  ) {
    return;
  }

  const target = event.target;
  if (
    target instanceof HTMLInputElement ||
    target instanceof HTMLTextAreaElement ||
    target instanceof HTMLSelectElement ||
    (target instanceof HTMLElement && target.isContentEditable)
  ) {
    return;
  }

  const command = KEY_COMMANDS[event.key.toLowerCase()];
  if (command === undefined) {
    return;
  }

  event.preventDefault();
  if (command === 'C') {
    void captureWaveform();
  } else {
    void sendCommand(command);
  }
}

function bindEvents(): void {
  ui.connectButton.addEventListener('click', () => {
    void handleConnectClick();
  });
  ui.connectOtherButton.addEventListener('click', () => {
    void handleConnectOtherClick();
  });
  ui.disconnectButton.addEventListener('click', () => {
    void handleDisconnectClick();
  });
  ui.demoToggle.addEventListener('change', () => {
    void handleDemoToggle();
  });

  ui.cmdCButton.addEventListener('click', () => {
    void captureWaveform();
  });
  ui.cmdSButton.addEventListener('click', () => {
    void sendCommand('S');
  });
  ui.cmdLButton.addEventListener('click', () => {
    void sendCommand('L');
  });
  ui.cmdRButton.addEventListener('click', () => {
    void sendCommand('R');
  });
  ui.cmdOButton.addEventListener('click', () => {
    void sendCommand('O');
  });
  ui.cmdAButton.addEventListener('click', () => {
    void sendCommand('A');
  });
  ui.cmdStatusButton.addEventListener('click', () => {
    void sendCommand('?');
  });
  ui.cmdVersionButton.addEventListener('click', () => {
    void sendCommand('V');
  });

  ui.ddsHoldSendButton.addEventListener('click', () => {
    void handleDdsHold('send');
  });
  ui.ddsHoldCaptureButton.addEventListener('click', () => {
    void handleDdsHold('capture');
  });
  ui.ddsHoldOffButton.addEventListener('click', () => {
    void handleDdsHold('off');
  });

  ui.vrefInput.addEventListener('change', handleVrefChange);
  ui.frontendScaleInput.addEventListener('change', handleFrontendScaleChange);
  ui.samplesPerFrameInput.addEventListener('change', handleSamplesPerFrameChange);

  ui.sweepPresetSelect.addEventListener('change', handleSweepPresetChange);
  for (const input of [
    ui.sweepFminInput,
    ui.sweepFmaxInput,
    ui.sweepPointsInput,
    ui.sweepSettleInput,
  ]) {
    input.addEventListener('input', handleSweepInputChange);
  }
  ui.extendSweep.addEventListener('click', () => {
    ui.setSweepConfig({ fMinHz: 100, fMaxHz: 250000, points: 61, settleMs: 10 }, null);
    handleSweepInputChange();
    void sendCommand('S');
  });
  ui.sweepApplyButton.addEventListener('click', () => {
    void handleSweepApply();
  });
  ui.doubleClickSelect.addEventListener('change', handleDoubleClickChange);
  ui.doubleClickApplyButton.addEventListener('click', () => {
    void handleDoubleClickApply();
  });
  ui.clickTestToggleButton.addEventListener('click', () => {
    void handleClickTestToggle();
  });
  ui.faultRunButton.addEventListener('click', handleFaultRun);
  ui.faultBaselineButton.addEventListener('click', handleFaultBaseline);
  ui.clickTestPad.addEventListener('click', handleClickTestPad);
  ui.clickTestPad.addEventListener('keydown', (event) => {
    if (event.key === 'Enter' || event.key === ' ') {
      event.preventDefault();
      handleClickTestPad();
    }
  });

  ui.clearLogButton.addEventListener('click', () => {
    ui.clearLog();
  });
  ui.exportWaveformButton.addEventListener('click', handleExportWaveform);
  ui.exportSweepButton.addEventListener('click', handleExportSweep);
  ui.exportZipButton.addEventListener('click', handleExportZip);
  ui.exportSessionButton.addEventListener('click', handleExportSession);

  ui.importSweepButton.addEventListener('click', () => {
    ui.importSweepFileInput.click();
  });
  ui.importSessionButton.addEventListener('click', () => {
    ui.importSessionFileInput.click();
  });
  ui.importSweepFileInput.addEventListener('change', () => {
    const file = ui.importSweepFileInput.files?.[0] ?? null;
    ui.importSweepFileInput.value = '';
    if (file !== null) {
      void handleImportSweepCsv(file);
    }
  });
  ui.importSessionFileInput.addEventListener('change', () => {
    const file = ui.importSessionFileInput.files?.[0] ?? null;
    ui.importSessionFileInput.value = '';
    if (file !== null) {
      void handleImportSessionJson(file);
    }
  });

  document.addEventListener('keydown', handleKeyDown);
}

function initialize(): void {
  bindEvents();

  syncSweepFormFromPreset();
  updateSweepEstimate(DEFAULT_SWEEP_CONFIG);
  ui.setClickTestActive(false);
  ui.setClickTestPad('idle', 0, ui.readDoubleClickMs());

  const supported = SerialConnection.isSupported();
  ui.setSupported(supported);

  if (!supported) {
    ui.setConnectionState('error', 'Web Serial 不可用');
    ui.setCommandStatus('浏览器不支持 Web Serial', 'error');
    ui.appendLog(
      'error',
      'Web Serial 不可用：请使用桌面版 Chrome / Edge，并通过 http://127.0.0.1 或 http://localhost 打开。',
    );
    ui.appendLog('info', '仍可打开演示模式：虚拟 2019D 不依赖 Web Serial。');
    return;
  }

  ui.setConnectionState('idle', '未连接');
  ui.appendLog('info', 'Web Serial 可用：连接 STM32 虚拟串口，或打开演示模式离线查看');
  void refreshPorts();

  navigator.serial.addEventListener('connect', () => {
    void refreshPorts();
  });
  navigator.serial.addEventListener('disconnect', () => {
    void refreshPorts();
  });
}

initialize();
