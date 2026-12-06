/**
 * DOM 缓存与展示格式化。
 *
 * 所有外部数据（设备行、扫频 CSV、用户输入）都以 textContent 写入，
 * 不使用 innerHTML，避免把串口内容当成 HTML 解析。
 */

import type {
  SweepPoint,
  SweepResult,
  WaveformAnalysis,
} from '../src/core/index.ts';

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
  return `${millivolts.toFixed(1)} mV`;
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
  readonly cmdRButton: HTMLButtonElement;
  readonly cmdOButton: HTMLButtonElement;
  readonly cmdAButton: HTMLButtonElement;
  readonly cmdStatusButton: HTMLButtonElement;
  readonly cmdVersionButton: HTMLButtonElement;
  readonly commandButtons: HTMLButtonElement[];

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
  readonly exportSessionButton: HTMLButtonElement;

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
    this.cmdRButton = byId<HTMLButtonElement>('cmd-r');
    this.cmdOButton = byId<HTMLButtonElement>('cmd-o');
    this.cmdAButton = byId<HTMLButtonElement>('cmd-a');
    this.cmdStatusButton = byId<HTMLButtonElement>('cmd-status');
    this.cmdVersionButton = byId<HTMLButtonElement>('cmd-version');
    this.commandButtons = [
      this.cmdCButton,
      this.cmdSButton,
      this.cmdRButton,
      this.cmdOButton,
      this.cmdAButton,
      this.cmdStatusButton,
      this.cmdVersionButton,
    ];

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
    this.#connected = state === 'connected';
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

  resetSweep(): void {
    this.sweepMidGain.textContent = '—';
    this.sweepCutoff.textContent = '—';
    this.updateSweepPointCount(0);
    this.setSweepProgress(0, 0);
    this.sweepMeta.textContent = '—';
    this.renderSweepPoints([]);
  }

  updateSweepSummary(result: SweepResult): void {
    this.sweepMidGain.textContent = formatDb(result.midGainDb);
    this.sweepCutoff.textContent =
      result.cutoffHz > 0 ? formatFrequency(result.cutoffHz) : '未找到';
    this.updateSweepPointCount(result.points.length);
    this.setSweepProgress(result.points.length, result.points.length);
    this.sweepMeta.textContent = `扫频 #${result.seq} · ${result.points.length} 点 · ${formatClock(result.receivedAt)}`;
  }

  updateCutoff(hertz: number): void {
    this.sweepCutoff.textContent =
      hertz > 0 ? formatFrequency(hertz) : '未找到';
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
      !this.#connected || this.#demo || this.#busy || this.#connecting;
    for (const button of this.commandButtons) {
      button.disabled = commandsDisabled;
    }
  }
}
