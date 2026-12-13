/**
 * DOM 缓存与展示格式化。
 *
 * 所有外部数据（设备行、扫频 CSV、用户输入）都以 textContent 写入，
 * 不使用 innerHTML，避免把串口内容当成 HTML 解析。
 */

import { sweepWarning } from '../src/core/analysis/quality.ts';
import type {
  SweepPoint,
  SweepResult,
  WaveformAnalysis,
} from '../src/core/index.ts';
import { analyzeSweep, DOUBLE_CLICK_LEVELS, SWEEP_PRESETS } from '../src/core/index.ts';

export type ConnectionState =
  | 'idle'
  | 'connecting'
  | 'connected'
  | 'disconnected'
  | 'error'
  | 'demo';

export type LogLevel = 'info' | 'ok' | 'warn' | 'error' | 'rx' | 'tx';
export type StatusLevel = 'info' | 'ok' | 'warn' | 'error';

export type PortOption = {
  value: string;
  label: string;
};

const DEVICE_STATE_LABELS: Readonly<Record<string, string>> = {
  IDLE: '空闲',
  SET_FREQ: '设置频点',
  SETTLE: '等待稳定',
  ACQUIRE: '采集中',
  ANALYZE: '分析中',
  STORE: '存储中',
  REPORT: '测量完成',
  ACQ: '采集中',
  ACQUIRING: '采集中',
  SWEEP: '扫频中',
  MEASURE: '测量中',
  DONE: '完成',
  ERROR: '错误',
  BUSY: '忙',
  DEMO: '演示',
  IMPORTED: '导入记录',
  UNKNOWN: '未知',
};

function byId<T extends HTMLElement>(id: string): T {
  const element = document.getElementById(id);
  if (element === null) {
    throw new Error(`缺少 DOM 元素 #${id}`);
  }
  return element as T;
}

function isFiniteNumber(value: number): boolean {
  return Number.isFinite(value);
}

/** 电压（V）转成卡片用的 mV 文本。 */
export function formatVoltage(volts: number): string {
  if (!isFiniteNumber(volts)) {
    return '—';
  }
  const millivolts = volts * 1000;
  return `${millivolts.toFixed(Math.abs(millivolts) >= 100 ? 0 : 1)} mV`;
}

/** 同时给出 mV 与 V，便于与固件 / LCD 对照。 */
export function formatVoltagePair(volts: number): string {
  if (!isFiniteNumber(volts)) {
    return '—';
  }
  return `${formatVoltage(volts)} / ${volts.toFixed(3)} V`;
}

/** 已经是 mV 的数值（扫频 CSV 的 Vpp 列）。 */
export function formatMv(millivolts: number): string {
  if (!isFiniteNumber(millivolts)) {
    return '—';
  }
  return `${trimFixed(millivolts.toFixed(3))} mV`;
}

export function formatDb(value: number): string {
  if (!isFiniteNumber(value)) {
    return '—';
  }
  const normalized = Math.abs(value) < 0.005 ? 0 : value;
  return `${normalized.toFixed(2)} dB`;
}

function trimFixed(value: string): string {
  if (value.includes('.')) {
    return value.replace(/0+$/u, '').replace(/\.$/u, '');
  }
  return value;
}

export function formatFrequency(hertz: number): string {
  if (!isFiniteNumber(hertz) || hertz < 0) {
    return '—';
  }
  if (hertz >= 1e6) {
    return `${trimFixed((hertz / 1e6).toFixed(3))} MHz`;
  }
  if (hertz >= 1e3) {
    return `${trimFixed((hertz / 1e3).toFixed(3))} kHz`;
  }
  return `${trimFixed(hertz.toFixed(hertz >= 10 ? 1 : 2))} Hz`;
}

/**
 * −3 dB 截止频率的展示文本。
 *
 * cutoffHz = 0 表示扫频范围内没有“从 threshold 上方跌到下方”的交点。
 * 若最高频点仍在 mid−3 dB 以上，显示本次扫频上限作为下界。
 */
export function formatSweepCutoff(result: SweepResult): string {
  if (!Number.isFinite(result.midGainDb)) return '未覆盖 1 kHz';
  if (result.cutoffHz > 0) {
    return formatFrequency(result.cutoffHz);
  }

  let highest: SweepPoint | null = null;
  for (const point of result.points) {
    if (highest === null || point.freqHz > highest.freqHz) {
      highest = point;
    }
  }
  if (
    highest !== null &&
    isFiniteNumber(result.midGainDb) &&
    isFiniteNumber(highest.gainDb) &&
    highest.gainDb >= result.midGainDb - 3
  ) {
    return `> ${formatFrequency(highest.freqHz)}`;
  }
  return '未找到';
}

/** 诊断结束后 @STATUS 会恢复用户配置，结果频段只能取自本次 CSV。 */
export function sweepRange(result: SweepResult): { detail: string; canExtend: boolean } {
  if (!result.points.length) return { detail: '', canExtend: false };
  let min = Infinity;
  let max = 0;
  for (const { freqHz } of result.points) {
    min = Math.min(min, freqHz);
    max = Math.max(max, freqHz);
  }
  const missing = Number.isFinite(result.midGainDb) && result.cutoffHz === 0;
  const detail = `本次 ${formatFrequency(min)}–${formatFrequency(max)}`;
  return {
    detail: missing ? detail + '，未测到上限交点' : detail,
    canExtend: missing && max < 250000,
  };
}

export function formatPhase(degrees: number): string {
  if (!isFiniteNumber(degrees)) {
    return '—';
  }
  return `${degrees.toFixed(1)}°`;
}

/** 电阻（Ω）转成卡片文本；0 或非有限数表示设备尚未给出结果。 */
export function formatResistance(ohms: number): string {
  if (!isFiniteNumber(ohms) || ohms <= 0) {
    return '—';
  }
  if (ohms >= 1e3) {
    return `${trimFixed((ohms / 1e3).toFixed(2))} kΩ`;
  }
  return `${trimFixed(ohms.toFixed(1))} Ω`;
}

export function describeDeviceState(raw: string): string {
  const key = raw.trim().toUpperCase();
  return DEVICE_STATE_LABELS[key] ?? (raw.trim().length > 0 ? raw : '未知');
}

function formatClock(timestamp: number): string {
  return new Date(timestamp).toLocaleTimeString('zh-CN', { hour12: false });
}

export class Ui {
  readonly supportBadge: HTMLSpanElement;
  readonly supportBanner: HTMLElement;
  readonly connectionDot: HTMLSpanElement;
  readonly connectionStatus: HTMLSpanElement;
  readonly portSelect: HTMLSelectElement;
  readonly connectButton: HTMLButtonElement;
  readonly connectOtherButton: HTMLButtonElement;
  readonly disconnectButton: HTMLButtonElement;
  readonly demoToggle: HTMLInputElement;

  readonly vrefInput: HTMLInputElement;
  readonly frontendScaleInput: HTMLInputElement;
  readonly samplesPerFrameInput: HTMLInputElement;

  readonly cmdCButton: HTMLButtonElement;
  readonly cmdSButton: HTMLButtonElement;
  readonly cmdLButton: HTMLButtonElement;
  readonly cmdRButton: HTMLButtonElement;
  readonly cmdOButton: HTMLButtonElement;
  readonly cmdAButton: HTMLButtonElement;
  readonly cmdStatusButton: HTMLButtonElement;
  readonly cmdVersionButton: HTMLButtonElement;
  readonly commandButtons: HTMLButtonElement[];

  readonly ddsHoldFreqInput: HTMLInputElement;
  readonly ddsHoldAsfInput: HTMLInputElement;
  readonly ddsHoldSendButton: HTMLButtonElement;
  readonly ddsHoldCaptureButton: HTMLButtonElement;
  readonly ddsHoldOffButton: HTMLButtonElement;
  readonly ddsHoldStatus: HTMLElement;

  readonly sweepPresetSelect: HTMLSelectElement;
  readonly sweepFminInput: HTMLInputElement;
  readonly sweepFmaxInput: HTMLInputElement;
  readonly sweepPointsInput: HTMLInputElement;
  readonly sweepSettleInput: HTMLInputElement;
  readonly sweepEstimate: HTMLElement;
  readonly sweepApplyButton: HTMLButtonElement;
  readonly doubleClickSelect: HTMLSelectElement;
  readonly doubleClickApplyButton: HTMLButtonElement;
  readonly clickTestToggleButton: HTMLButtonElement;
  readonly clickTestPad: HTMLElement;
  readonly clickTestResult: HTMLElement;
  readonly clickTestDetail: HTMLElement;
  readonly clickTestDevice: HTMLElement;
  readonly faultRunButton: HTMLButtonElement;
  readonly faultBaselineButton: HTMLButtonElement;
  readonly faultStatus: HTMLElement;
  readonly faultResultBox: HTMLElement;
  readonly faultCode: HTMLElement;
  readonly faultConfidence: HTMLElement;
  readonly faultAdvice: HTMLElement;
  readonly faultMetrics: HTMLElement;
  readonly faultLocal: HTMLElement;

  readonly firmwareVersion: HTMLSpanElement;
  readonly deviceState: HTMLElement;
  readonly sampleCount: HTMLElement;
  readonly waveformCount: HTMLElement;
  readonly sweepCount: HTMLElement;
  readonly commandStatus: HTMLElement;

  readonly waveformMeta: HTMLSpanElement;
  readonly sweepMeta: HTMLSpanElement;

  readonly ch1Vpp: HTMLElement;
  readonly ch1Dc: HTMLElement;
  readonly ch2Vpp: HTMLElement;
  readonly ch2Dc: HTMLElement;
  readonly phaseDiff: HTMLElement;
  readonly inputResistance: HTMLElement;
  readonly outputResistance: HTMLElement;
  readonly sweepMidGain: HTMLElement;
  readonly cutoffDetail = byId<HTMLElement>('cutoff-detail');
  readonly extendSweep = byId<HTMLButtonElement>('extend-sweep');
  readonly sweepCutoff: HTMLElement;
  readonly sweepPoints: HTMLElement;

  readonly sweepProgress: HTMLSpanElement;
  readonly sweepTableBody: HTMLTableSectionElement;

  readonly waveformPlotContainer: HTMLElement;
  readonly bodePlotContainer: HTMLElement;

  readonly log: HTMLDivElement;
  readonly clearLogButton: HTMLButtonElement;

  readonly exportWaveformButton: HTMLButtonElement;
  readonly exportSweepButton: HTMLButtonElement;
  readonly exportZipButton = byId<HTMLButtonElement>('export-zip');
  readonly waveQuality = byId<HTMLElement>('wave-quality');
  readonly sweepQuality = byId<HTMLElement>('sweep-quality');
  readonly exportSessionButton: HTMLButtonElement;
  readonly importSweepButton: HTMLButtonElement;
  readonly importSessionButton: HTMLButtonElement;
  readonly importSweepFileInput: HTMLInputElement;
  readonly importSessionFileInput: HTMLInputElement;

  #supported = true;
  #connected = false;
  #connecting = false;
  #demo = false;
  #busy = false;

  constructor() {
    this.supportBadge = byId<HTMLSpanElement>('support-badge');
    this.supportBanner = byId<HTMLElement>('support-banner');
    this.connectionDot = byId<HTMLSpanElement>('connection-dot');
    this.connectionStatus = byId<HTMLSpanElement>('connection-status');
    this.portSelect = byId<HTMLSelectElement>('port-select');
    this.connectButton = byId<HTMLButtonElement>('connect-button');
    this.connectOtherButton = byId<HTMLButtonElement>('connect-other-button');
    this.disconnectButton = byId<HTMLButtonElement>('disconnect-button');
    this.demoToggle = byId<HTMLInputElement>('demo-toggle');

    this.vrefInput = byId<HTMLInputElement>('vref-input');
    this.frontendScaleInput = byId<HTMLInputElement>('frontend-scale-input');
    this.samplesPerFrameInput = byId<HTMLInputElement>('samples-per-frame-input');

    this.cmdCButton = byId<HTMLButtonElement>('cmd-c');
    this.cmdSButton = byId<HTMLButtonElement>('cmd-s');
    this.cmdLButton = byId<HTMLButtonElement>('cmd-l');
    this.cmdRButton = byId<HTMLButtonElement>('cmd-r');
    this.cmdOButton = byId<HTMLButtonElement>('cmd-o');
    this.cmdAButton = byId<HTMLButtonElement>('cmd-a');
    this.cmdStatusButton = byId<HTMLButtonElement>('cmd-status');
    this.cmdVersionButton = byId<HTMLButtonElement>('cmd-version');

    this.ddsHoldFreqInput = byId<HTMLInputElement>('dds-hold-freq');
    this.ddsHoldAsfInput = byId<HTMLInputElement>('dds-hold-asf');
    this.ddsHoldSendButton = byId<HTMLButtonElement>('dds-hold-send');
    this.ddsHoldCaptureButton = byId<HTMLButtonElement>('dds-hold-capture');
    this.ddsHoldOffButton = byId<HTMLButtonElement>('dds-hold-off');
    this.ddsHoldStatus = byId<HTMLElement>('dds-hold-status');

    this.commandButtons = [
      this.cmdCButton,
      this.cmdSButton,
      this.cmdLButton,
      this.cmdRButton,
      this.cmdOButton,
      this.cmdAButton,
      this.cmdStatusButton,
      this.cmdVersionButton,
      this.ddsHoldSendButton,
      this.ddsHoldCaptureButton,
      this.ddsHoldOffButton,
    ];

    this.sweepPresetSelect = byId<HTMLSelectElement>('sweep-preset');
    this.sweepFminInput = byId<HTMLInputElement>('sweep-fmin');
    this.sweepFmaxInput = byId<HTMLInputElement>('sweep-fmax');
    this.sweepPointsInput = byId<HTMLInputElement>('sweep-points-config');
    this.sweepSettleInput = byId<HTMLInputElement>('sweep-settle');
    this.sweepEstimate = byId<HTMLElement>('sweep-estimate');
    this.sweepApplyButton = byId<HTMLButtonElement>('sweep-apply');
    this.doubleClickSelect = byId<HTMLSelectElement>('double-click-select');
    this.doubleClickApplyButton = byId<HTMLButtonElement>('double-click-apply');
    this.clickTestToggleButton = byId<HTMLButtonElement>('click-test-toggle');
    this.clickTestPad = byId<HTMLElement>('click-test-pad');
    this.clickTestResult = byId<HTMLElement>('click-test-result');
    this.clickTestDetail = byId<HTMLElement>('click-test-detail');
    this.clickTestDevice = byId<HTMLElement>('click-test-device');
    this.faultRunButton = byId<HTMLButtonElement>('fault-run');
    this.faultBaselineButton = byId<HTMLButtonElement>('fault-baseline');
    this.faultStatus = byId<HTMLElement>('fault-status');
    this.faultResultBox = byId<HTMLElement>('fault-result');
    this.faultCode = byId<HTMLElement>('fault-code');
    this.faultConfidence = byId<HTMLElement>('fault-confidence');
    this.faultAdvice = byId<HTMLElement>('fault-advice');
    this.faultMetrics = byId<HTMLElement>('fault-metrics');
    this.faultLocal = byId<HTMLElement>('fault-local');
    this.commandButtons.push(
      this.extendSweep,
      this.sweepApplyButton,
      this.doubleClickApplyButton,
      this.clickTestToggleButton,
    );

    this.populateSweepPresets();
    this.populateDoubleClickLevels();

    this.firmwareVersion = byId<HTMLSpanElement>('firmware-version');
    this.deviceState = byId<HTMLElement>('device-state');
    this.sampleCount = byId<HTMLElement>('sample-count');
    this.waveformCount = byId<HTMLElement>('waveform-count');
    this.sweepCount = byId<HTMLElement>('sweep-count');
    this.commandStatus = byId<HTMLElement>('command-status');

    this.waveformMeta = byId<HTMLSpanElement>('waveform-meta');
    this.sweepMeta = byId<HTMLSpanElement>('sweep-meta');

    this.ch1Vpp = byId<HTMLElement>('ch1-vpp');
    this.ch1Dc = byId<HTMLElement>('ch1-dc');
    this.ch2Vpp = byId<HTMLElement>('ch2-vpp');
    this.ch2Dc = byId<HTMLElement>('ch2-dc');
    this.phaseDiff = byId<HTMLElement>('phase-diff');
    this.inputResistance = byId<HTMLElement>('input-resistance');
    this.outputResistance = byId<HTMLElement>('output-resistance');
    this.sweepMidGain = byId<HTMLElement>('sweep-mid-gain');
    this.sweepCutoff = byId<HTMLElement>('sweep-cutoff');
    this.sweepPoints = byId<HTMLElement>('sweep-points');

    this.sweepProgress = byId<HTMLSpanElement>('sweep-progress');
    this.sweepTableBody = byId<HTMLTableSectionElement>('sweep-table-body');

    this.waveformPlotContainer = byId<HTMLElement>('waveform-plot');
    this.bodePlotContainer = byId<HTMLElement>('bode-plot');

    this.log = byId<HTMLDivElement>('log');
    this.clearLogButton = byId<HTMLButtonElement>('clear-log');

    this.exportWaveformButton = byId<HTMLButtonElement>('export-waveform');
    this.exportSweepButton = byId<HTMLButtonElement>('export-sweep');
    this.exportSessionButton = byId<HTMLButtonElement>('export-session');
    this.importSweepButton = byId<HTMLButtonElement>('import-sweep');
    this.importSessionButton = byId<HTMLButtonElement>('import-session');
    this.importSweepFileInput = byId<HTMLInputElement>('import-sweep-file');
    this.importSessionFileInput = byId<HTMLInputElement>('import-session-file');

    this.resetCounters();
    this.resetWaveform();
    this.resetSweep();
    this.setConnectionState('idle', '未连接');
  }

  setSupported(supported: boolean): void {
    this.#supported = supported;
    this.supportBadge.textContent = supported ? 'Web Serial 可用' : 'Web Serial 不可用';
    this.supportBadge.dataset.state = supported ? 'ok' : 'error';
    this.supportBanner.hidden = supported;
    this.#refreshControls();
  }

  setConnectionState(state: ConnectionState, message: string): void {
    this.#connected = state === 'connected' || state === 'demo';
    this.#connecting = state === 'connecting';
    this.connectionDot.dataset.state = state;
    this.connectionStatus.dataset.state = state;
    this.connectionStatus.textContent = message;
    this.#refreshControls();
  }

  setCommandsBusy(busy: boolean): void {
    this.#busy = busy;
    this.#refreshControls();
  }

  setDemoMode(active: boolean): void {
    this.#demo = active;
    this.demoToggle.checked = active;
    this.#refreshControls();
  }

  setPorts(options: PortOption[]): void {
    const previous = this.portSelect.value;
    const fragment = document.createDocumentFragment();
    const prompt = document.createElement('option');
    prompt.value = 'prompt';
    prompt.textContent = 'STM32 虚拟串口（0483:5740）';
    fragment.append(prompt);

    for (const option of options) {
      const element = document.createElement('option');
      element.value = option.value;
      element.textContent = option.label;
      fragment.append(element);
    }

    this.portSelect.replaceChildren(fragment);
    const values = ['prompt', ...options.map((option) => option.value)];
    this.portSelect.value = values.includes(previous) ? previous : 'prompt';
  }

  setFirmwareVersion(version: string): void {
    this.firmwareVersion.textContent = `固件：${version}`;
  }

  setDeviceState(raw: string, mode = ''): void {
    const key = raw.trim().toUpperCase();
    const modeKey = mode.trim().toUpperCase();
    const modeLabel =
      modeKey === 'RIN' ? '输入电阻' : modeKey === 'ROUT' ? '输出电阻' : '';
    const stateLabel = describeDeviceState(raw);
    this.deviceState.textContent =
      modeLabel.length > 0 ? `${stateLabel} · ${modeLabel}` : stateLabel;
    this.deviceState.dataset.state = key;
    this.deviceState.dataset.mode = modeKey;
  }

  setCommandStatus(text: string, level: StatusLevel): void {
    this.commandStatus.textContent = text;
    this.commandStatus.dataset.level = level;
  }

  /** DDS 单点测试面板：读取频率/ASF（未校验）。 */
  readDdsHoldInputs(): { freqHz: number; asf: number } {
    return {
      freqHz: Number(this.ddsHoldFreqInput.value),
      asf: Number(this.ddsHoldAsfInput.value),
    };
  }

  setDdsHoldStatus(text: string, level: StatusLevel): void {
    this.ddsHoldStatus.textContent = text;
    this.ddsHoldStatus.dataset.level = level;
  }

  /** 持续扫频按钮：运行中高亮，文字改为“持续扫频中”。 */
  setContinuousSweep(active: boolean): void {
    this.cmdLButton.classList.toggle('active', active);
    const label = this.cmdLButton.querySelector('span');
    if (label !== null) {
      label.textContent = active ? '持续扫频中' : '持续扫频';
    }
  }

  /** 扫频预设下拉：第一项是自定义，后面跟 SWEEP_PRESETS。 */
  populateSweepPresets(): void {
    const fragment = document.createDocumentFragment();
    const custom = document.createElement('option');
    custom.value = 'custom';
    custom.textContent = '自定义参数';
    fragment.append(custom);

    for (const preset of SWEEP_PRESETS) {
      const option = document.createElement('option');
      option.value = preset.id;
      option.textContent = preset.label;
      fragment.append(option);
    }

    this.sweepPresetSelect.replaceChildren(fragment);
    this.sweepPresetSelect.value = 'standard';
  }

  /** 双击挡位下拉：直接使用固件允许的 150–750 ms 范围。 */
  populateDoubleClickLevels(): void {
    const fragment = document.createDocumentFragment();
    for (const level of DOUBLE_CLICK_LEVELS) {
      const option = document.createElement('option');
      option.value = String(level.ms);
      option.textContent = level.label;
      fragment.append(option);
    }
    this.doubleClickSelect.replaceChildren(fragment);
    this.doubleClickSelect.value = '450';
  }

  /** 当前表单里的扫频值（未校验）。 */
  readSweepInputs(): { fMinHz: number; fMaxHz: number; points: number; settleMs: number } {
    return {
      fMinHz: Number(this.sweepFminInput.value),
      fMaxHz: Number(this.sweepFmaxInput.value),
      points: Number(this.sweepPointsInput.value),
      settleMs: Number(this.sweepSettleInput.value),
    };
  }

  /** 把一组扫频参数写回表单，并尽量匹配预设。 */
  setSweepConfig(
    config: { fMinHz: number; fMaxHz: number; points: number; settleMs: number },
    presetId: string | null,
  ): void {
    this.sweepFminInput.value = String(config.fMinHz);
    this.sweepFmaxInput.value = String(config.fMaxHz);
    this.sweepPointsInput.value = String(config.points);
    this.sweepSettleInput.value = String(config.settleMs);
    this.sweepPresetSelect.value = presetId ?? 'custom';
  }

  setSweepEstimate(text: string): void {
    this.sweepEstimate.textContent = text;
  }

  readDoubleClickMs(): number {
    return Number(this.doubleClickSelect.value);
  }

  /** 选中与设备一致的双击窗口；不在挡位表里时补一个“设备：N ms”选项。 */
  setDoubleClickMs(ms: number): void {
    if (!Number.isFinite(ms) || ms <= 0) {
      return;
    }
    const value = String(Math.round(ms));
    const existing = Array.from(this.doubleClickSelect.options).find(
      (option) => option.value === value,
    );
    if (existing !== undefined) {
      this.doubleClickSelect.value = value;
      return;
    }

    const option = document.createElement('option');
    option.value = value;
    option.textContent = `设备：${value} ms`;
    this.doubleClickSelect.append(option);
    this.doubleClickSelect.value = value;
  }

  setClickTestActive(active: boolean): void {
    this.clickTestToggleButton.querySelector('span')!.textContent = active
      ? '退出板载测试'
      : '进入板载测试';
    this.clickTestPad.dataset.active = active ? 'on' : 'off';
    if (!active) {
      this.clickTestDevice.textContent =
        '板载：未收到 @CLICK（需先进入测试模式）';
      this.clickTestDevice.dataset.state = 'idle';
    }
  }

  /** 主机侧鼠标双击测试区。 */
  setClickTestPad(
    state: 'idle' | 'wait' | 'pass' | 'fail',
    intervalMs: number,
    thresholdMs: number,
  ): void {
    this.clickTestPad.dataset.state = state;
    if (state === 'idle') {
      this.clickTestResult.textContent = '双击这里测试';
      this.clickTestDetail.textContent = `当前窗口 ${thresholdMs} ms`;
      return;
    }
    if (state === 'wait') {
      this.clickTestResult.textContent = '再点一下';
      this.clickTestDetail.textContent = `第一次已记录，窗口 ${thresholdMs} ms`;
      return;
    }
    this.clickTestResult.textContent = state === 'pass' ? '通过' : '太慢';
    this.clickTestDetail.textContent = `间隔 ${intervalMs} ms / 窗口 ${thresholdMs} ms`;
  }

  /** 板载 KEY1 短按间隔（@CLICK）。 */
  setClickTestDevice(message: {
    intervalMs: number;
    thresholdMs: number;
    pass: boolean;
    count: number;
    first: boolean;
  }): void {
    this.clickTestDevice.dataset.state = message.pass ? 'pass' : 'fail';
    if (message.first) {
      this.clickTestDevice.textContent =
        `板载第 ${message.count} 次短按：已记录，等待第二次（窗口 ${message.thresholdMs} ms）`;
      this.clickTestDevice.dataset.state = 'wait';
      return;
    }
    const verdict = message.pass ? '通过' : '太慢';
    this.clickTestDevice.textContent =
      `板载第 ${message.count} 次短按：间隔 ${message.intervalMs} ms / 窗口 ${message.thresholdMs} ms → ${verdict}`;
  }

  /** 故障诊断面板的状态行。 */
  setFaultStatus(text: string, level: StatusLevel): void {
    this.faultStatus.textContent = text;
    this.faultStatus.dataset.level = level;
  }

  /** 主结果（可来自固件 @FAULT，也可来自本机分析）。 */
  setFaultResult(view: {
    state: 'ok' | 'fault' | 'warn' | 'idle';
    codeText: string;
    confidenceText: string;
    advice: string;
    metrics: string;
    source: string;
  }): void {
    this.faultResultBox.dataset.state = view.state;
    this.faultCode.textContent = view.codeText;
    this.faultConfidence.textContent = view.confidenceText;
    this.faultAdvice.textContent = view.advice;
    this.faultMetrics.textContent = view.metrics;
    this.faultStatus.textContent = `${view.source}诊断完成`;
    this.faultStatus.dataset.level = view.state === 'fault' ? 'warn' : 'ok';
  }

  /** 主机本机复核结果；不覆盖板载主结果。 */
  setFaultLocal(text: string, level: StatusLevel = 'info'): void {
    this.faultLocal.textContent = `主机复核：${text}`;
    this.faultLocal.dataset.level = level;
  }

  resetFault(): void {
    this.faultResultBox.dataset.state = 'idle';
    this.faultCode.textContent = '—';
    this.faultConfidence.textContent = '—';
    this.faultAdvice.textContent =
      '连接板子后点“运行诊断”会自动执行 RIN → ROUT → 快速扫频；也可以先手动完成 R、O、S，再用当前数据在本机复核。';
    this.faultMetrics.textContent = '—';
    this.faultLocal.textContent = '主机复核：—';
    this.setFaultStatus('等待扫频与 R/O 数据', 'info');
  }

  updateSampleCount(count: number): void {
    this.sampleCount.textContent = String(count);
  }

  updateWaveformCount(count: number): void {
    this.waveformCount.textContent = String(count);
  }

  updateSweepPointCount(count: number): void {
    this.sweepCount.textContent = String(count);
    this.sweepPoints.textContent = `${count} 点`;
  }

  setSweepProgress(current: number, target: number): void {
    this.sweepProgress.textContent =
      target > 0 ? `${current} / ${target} 点` : `${current} 点`;
  }

  resetCounters(): void {
    this.updateSampleCount(0);
    this.updateWaveformCount(0);
    this.updateSweepPointCount(0);
    this.resetResistance();
  }

  resetWaveform(): void {
    this.waveQuality.textContent = '';
    this.ch1Vpp.textContent = '—';
    this.ch1Dc.textContent = '—';
    this.ch2Vpp.textContent = '—';
    this.ch2Dc.textContent = '—';
    this.phaseDiff.textContent = '—';
    this.waveformMeta.textContent = '—';
  }

  updateWaveformStats(analysis: WaveformAnalysis): void {
    this.ch1Vpp.textContent = formatVoltagePair(analysis.ch1Vpp);
    this.ch1Dc.textContent = formatVoltagePair(analysis.ch1Dc);
    this.ch2Vpp.textContent = formatVoltagePair(analysis.ch2Vpp);
    this.ch2Dc.textContent = formatVoltagePair(analysis.ch2Dc);
    this.phaseDiff.textContent = formatPhase(analysis.phaseDeg);
  }

  /** 更新输入/输出电阻卡片；0 或非有限值显示 —。 */
  updateResistance(rinOhm: number, routOhm: number): void {
    this.inputResistance.textContent = formatResistance(rinOhm);
    this.outputResistance.textContent = formatResistance(routOhm);
  }

  resetResistance(): void {
    this.updateResistance(0, 0);
  }

  setWaveformMeta(text: string): void {
    this.waveformMeta.textContent = text;
  }

  setSweepMeta(text: string): void {
    this.sweepMeta.textContent = text;
  }

  resetSweep(): void {
    this.sweepQuality.textContent = '';
    this.sweepMidGain.textContent = '—';
    this.sweepCutoff.textContent = '—';
    this.cutoffDetail.textContent = '';
    this.extendSweep.hidden = true;
    this.updateSweepPointCount(0);
    this.setSweepProgress(0, 0);
    this.sweepMeta.textContent = '—';
    this.renderSweepPoints([]);
  }

  updateSweepSummary(result: SweepResult): void {
    this.sweepMidGain.textContent = formatDb(result.midGainDb);
    const { lowCutoffHz } = analyzeSweep(result.points);
    const low = lowCutoffHz > 0 ? formatFrequency(lowCutoffHz) : '—';
    this.sweepCutoff.textContent = Number.isFinite(result.midGainDb)
      ? low + ' / ' + formatSweepCutoff(result)
      : '未覆盖 1 kHz';
    this.sweepQuality.textContent = sweepWarning(result.points);
    if (this.sweepQuality.textContent) this.sweepCutoff.textContent += '（待复核）';
    const range = sweepRange(result);
    this.cutoffDetail.textContent = range.detail;
    this.extendSweep.hidden = !range.canExtend;
    this.updateSweepPointCount(result.points.length);
    this.setSweepProgress(result.points.length, result.points.length);
    this.sweepMeta.textContent = `扫频 #${result.seq} · ${result.points.length} 点 · ${formatClock(result.receivedAt)}`;
  }

  updateCutoff(hertz: number): void {
    this.sweepCutoff.textContent =
      hertz > 0 ? '— / ' + formatFrequency(hertz) : '未找到';
  }

  renderSweepPoints(points: SweepPoint[], emptyText = '暂无扫频数据'): void {
    const fragment = document.createDocumentFragment();

    if (points.length === 0) {
      const row = document.createElement('tr');
      const cell = document.createElement('td');
      cell.colSpan = 5;
      cell.className = 'empty';
      cell.textContent = emptyText;
      row.append(cell);
      fragment.append(row);
      this.sweepTableBody.replaceChildren(fragment);
      return;
    }

    const ordered = points
      .slice()
      .sort((left, right) => left.freqHz - right.freqHz);

    for (const point of ordered) {
      const row = document.createElement('tr');
      const values = [
        formatFrequency(point.freqHz),
        formatMv(point.inputVppMv),
        formatMv(point.outputVppMv),
        formatDb(point.gainDb),
        formatPhase(point.phaseDeg),
      ];

      for (const value of values) {
        const cell = document.createElement('td');
        cell.textContent = value;
        row.append(cell);
      }
      fragment.append(row);
    }

    this.sweepTableBody.replaceChildren(fragment);
  }

  appendLog(level: LogLevel, message: string): void {
    const stickToBottom =
      this.log.scrollHeight - this.log.scrollTop - this.log.clientHeight < 48;

    const line = document.createElement('div');
    line.className = `log-line log-${level}`;

    const time = document.createElement('span');
    time.className = 'log-time';
    time.textContent = new Date().toLocaleTimeString('zh-CN', { hour12: false });

    const text = document.createElement('span');
    text.className = 'log-text';
    text.textContent = message;

    line.append(time, text);
    this.log.append(line);

    while (this.log.childElementCount > 200) {
      this.log.firstElementChild?.remove();
    }

    if (stickToBottom) {
      this.log.scrollTop = this.log.scrollHeight;
    }
  }

  clearLog(): void {
    this.log.replaceChildren();
  }

  #refreshControls(): void {
    const canPickPort =
      this.#supported && !this.#demo && !this.#connected && !this.#connecting;

    this.portSelect.disabled = !canPickPort;
    this.connectButton.disabled = !canPickPort;
    this.connectOtherButton.disabled = !canPickPort;
    this.disconnectButton.disabled = !this.#connected || this.#demo;
    this.demoToggle.disabled = this.#connecting;

    const commandsDisabled =
      !this.#connected || this.#busy || this.#connecting;
    for (const button of this.commandButtons) {
      button.disabled = commandsDisabled;
    }

    const faultDisabled =
      (!this.#supported && !this.#demo) || this.#connecting || this.#busy;
    this.faultRunButton.disabled = faultDisabled;
    this.faultBaselineButton.disabled = faultDisabled;
  }
}
