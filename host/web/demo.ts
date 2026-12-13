/**
 * 演示模式：在协议层模拟一台工作正常的 2019D。
 *
 * 数据基线来自仓库里的要求/实测文档，而不是随手编的曲线：
 *   - docs/HARDWARE-WIRING.md §5：正常态 1 kHz 输入 5.127 mVpp、
 *     输出 804.7 mVpp、ADC1 218.7 mVpp、ADC2 201.2 mVpp、
 *     CH1 通道增益 42.67、CH2 0.25、Rin 2.06 kΩ、Rout 2.82 kΩ；
 *   - docs/DUT-ANALYSIS.md §4：C2 旁路极点约 306 Hz（低频 -3 dB）、
 *     C3 高频极点约 173 kHz，通带平台增益 43.8–43.9 dB；
 *   - docs/REPORT-2019D.md §1.2：正常态基线汇总。
 *
 * 这里模拟的是“仪器本身工作正常”时的理想测量过程：DDS 频率正确、每个
 * 频点输入幅度稳定、没有 4 点周期伪象。演示设备只输出固件真正会发的文本行
 * （@OK/@ERR/@STATUS/@VERSION/@CLICK/@FAULT、800 行 ADC 码值、扫频 CSV），
 * 因此上位机的解析、绘图、统计与导出全部走真实代码路径。
 */

import {
  DEFAULT_SWEEP_CONFIG,
  DEFAULT_SWEEP_IDLE_MS,
  SWEEP_CSV_HEADER,
  analyzeSweep,
  diagnoseFault,
  estimateSweepMs,
  sweepFrequencies,
  validateSweepConfig,
  DOUBLE_CLICK_LIMITS,
} from '../src/core/index.ts';
import type {
  FaultResult,
  Sample,
  SweepConfig,
  SweepPoint,
  WaveformFrame,
} from '../src/core/index.ts';

/** 正常态 DUT + 三板通道的基线（见文件头引用的文档）。 */
export const DEMO_BASELINE = {
  /** 通带平台增益，1 kHz 增益另由模型计算。 */
  midGainDb: 43.9,
  /** C2 旁路极点：低频 -3 dB 约 300 Hz。 */
  fLowHz: 306,
  /** C3 + Cob 高频极点。 */
  fHighHz: 173_000,
  /** C1 输入耦合高通，7.2 Hz，在 100 Hz 以上可忽略。 */
  fInputHighpassHz: 7.2,
  rinOhm: 2060,
  routOhm: 2820,
  /** 1 kHz、FE 旁路、BE 空载时 DUT 输入端 Vpp。 */
  inputVppMv1k: 5.127,
  /** 同上，DUT 输出端 Vpp。 */
  outputVppMv1k: 804.7,
  /** DUT 输入 -> ADC1 的前端增益。 */
  ch1AdcGain: 42.67,
  /** DUT 输出 -> ADC2 的后端增益。 */
  ch2AdcGain: 0.25,
  /** 演示波形按默认 3.0 V ADC 参考换算成码值。 */
  adcVref: 3.0,
  /** 单极性 ADC 的中点偏置；两通道给 2 mV 差异，模拟真实偏置失配。 */
  ch1BiasV: 1.5,
  ch2BiasV: 1.502,
  sampleRateHz: 400_000,
  waveFreqHz: 1000,
  pointsPerFrame: 800,
} as const;

/** 固件 F 命令固定使用的快扫参数（docs/DUT-ANALYSIS.md §8）。 */
const DEMO_FAST_SWEEP: SweepConfig = {
  fMinHz: 100,
  fMaxHz: 250_000,
  points: 31,
  settleMs: 5,
};

const TWO_PI = Math.PI * 2;

/**
 * 正常态 DUT 的幅频 / 相频模型。
 *
 * 一阶近似：C2 旁路形成的高通（约 306 Hz）+ C1 输入高通（7.2 Hz）+
 * C3 输出低通（173 kHz），再叠加共射极的反相 180°。
 * 返回的 phaseDeg 是 输出相对输入的有符号相位差。
 */
export function demoTransfer(freqHz: number): {
  gainDb: number;
  phaseDeg: number;
} {
  const lowHighpass = freqHz / Math.hypot(freqHz, DEMO_BASELINE.fLowHz);
  const inputHighpass =
    freqHz / Math.hypot(freqHz, DEMO_BASELINE.fInputHighpassHz);
  const highLowpass = 1 / Math.hypot(1, freqHz / DEMO_BASELINE.fHighHz);
  const gainDb =
    DEMO_BASELINE.midGainDb +
    20 * Math.log10(lowHighpass * inputHighpass * highLowpass);
  const phaseDeg = wrapPhaseDeg(
    (-180 +
      (Math.atan(DEMO_BASELINE.fLowHz / freqHz) +
        Math.atan(DEMO_BASELINE.fInputHighpassHz / freqHz) -
        Math.atan(freqHz / DEMO_BASELINE.fHighHz)) *
        (180 / Math.PI)),
  );
  return { gainDb, phaseDeg };
}

/** 把任意角度折算到 −180° 至 180°。 */
function wrapPhaseDeg(degrees: number): number {
  const wrapped = ((degrees % 360) + 360) % 360;
  return wrapped > 180 ? wrapped - 360 : wrapped;
}

/** 扫频原始点上的确定性小纹波，让原始折线与 LOESS 拟合线可区分。 */
function sweepRippleDb(index: number): number {
  return 0.05 * Math.sin(index * 1.7) + 0.03 * Math.cos(index * 0.9);
}

/** 由 DUT 模型生成一个扫频点（输入幅度按正常态 5.127 mV 恒定）。 */
export function demoSweepPoint(freqHz: number, rippleDb = 0): SweepPoint {
  const { gainDb, phaseDeg } = demoTransfer(freqHz);
  const gain = gainDb + rippleDb;
  const inputVppMv = DEMO_BASELINE.inputVppMv1k;
  return {
    freqHz,
    inputVppMv,
    outputVppMv: inputVppMv * 10 ** (gain / 20),
    gainDb: gain,
    phaseDeg,
  };
}

export type DemoSweep = {
  points: SweepPoint[];
  midGainDb: number;
  cutoffHz: number;
};

/** 按给定参数生成一整次扫频（对数频点，与固件一致）。 */
export function buildDemoSweep(
  config: SweepConfig = DEFAULT_SWEEP_CONFIG,
): DemoSweep {
  const points = sweepFrequencies(config).map((hz, index) =>
    demoSweepPoint(hz, sweepRippleDb(index)),
  );
  const analysis = analyzeSweep(points);
  return { points, ...analysis };
}

function voltsToCode(volts: number): number {
  const code = Math.round((volts / DEMO_BASELINE.adcVref) * 4096);
  return Math.min(4095, Math.max(0, code));
}

/**
 * 生成一帧 1 kHz 双通道波形（ADC 码值，800 点 = 2 ms）。
 *
 * 幅度按 ADC 侧基线：CH1 218.7 mVpp、CH2 201.2 mVpp；两路都叠加
 * 1.5 V 中点偏置，保证单极性 ADC 不削顶。相位取 DUT 在 1 kHz 的
 * 真实相移（约 163°，共射反相 + C2 低频超前）。
 */
export function buildDemoWaveform(seq = 1): WaveformFrame {
  const samples: Sample[] = [];
  const amp1 =
    (DEMO_BASELINE.inputVppMv1k *
      DEMO_BASELINE.ch1AdcGain) /
    1000 /
    2;
  const amp2 =
    (DEMO_BASELINE.outputVppMv1k *
      DEMO_BASELINE.ch2AdcGain) /
    1000 /
    2;
  const phaseRad =
    -Math.PI +
    Math.atan(DEMO_BASELINE.fLowHz / DEMO_BASELINE.waveFreqHz) +
    Math.atan(DEMO_BASELINE.fInputHighpassHz / DEMO_BASELINE.waveFreqHz) -
    Math.atan(DEMO_BASELINE.waveFreqHz / DEMO_BASELINE.fHighHz);

  for (let index = 0; index < DEMO_BASELINE.pointsPerFrame; index += 1) {
    const time = index / DEMO_BASELINE.sampleRateHz;
    const theta = TWO_PI * DEMO_BASELINE.waveFreqHz * time;
    const ch1 = DEMO_BASELINE.ch1BiasV + amp1 * Math.sin(theta);
    const ch2 = DEMO_BASELINE.ch2BiasV + amp2 * Math.sin(theta + phaseRad);
    samples.push({ ch1: voltsToCode(ch1), ch2: voltsToCode(ch2) });
  }

  return { seq, receivedAt: Date.now(), samples };
}

type DemoBusy = 'none' | 'waveform' | 'sweep' | 'rin' | 'rout' | 'fault';

type DemoDeviceOptions = {
  /** 与真实串口一样，把一行文本交给上位机的协议路由。 */
  emit: (line: string) => void;
  /** 时间缩放：1 = 按固件真实耗时。 */
  timeScale?: number;
};

/**
 * 虚拟 2019D 设备。
 *
 * 命令语义、应答顺序与固件一致：@OK 先回、数据随后异步流出；测量期间
 * 其它测量命令返回 @ERR BUSY，A 可随时中止。演示模式因此能直接复用
 * CommandQueue / ProtocolRouter，而不需要在上位机里写一套假的 UI 更新。
 */
export class DemoDevice {
  #emit: (line: string) => void;
  #timeScale: number;

  #config: SweepConfig = { ...DEFAULT_SWEEP_CONFIG };
  #doubleClickMs = 450;
  #clickTest = false;
  #loop = false;
  #state = 'IDLE';
  #mode = 'NONE';
  #points = 0;
  #target = 0;
  #cutoffHz = 0;
  #rinOhm = 0;
  #routOhm = 0;
  #busy: DemoBusy = 'none';

  #timer: ReturnType<typeof setTimeout> | null = null;
  #disposed = false;
  #runToken = 0;

  #waveSeq = 0;
  #sweepIndex = 0;
  #sweepPoints: SweepPoint[] = [];
  #holdFreqHz = 0;
  #holdAsf = 0;

  #lastClickMs: number | null = null;
  #clickCount = 0;

  constructor(options: DemoDeviceOptions) {
    this.#emit = options.emit;
    this.#timeScale =
      Number.isFinite(options.timeScale) && (options.timeScale ?? 0) > 0
        ? (options.timeScale as number)
        : 1;
  }

  /** 进入演示模式时调用：清空计时器并恢复默认扫频配置。 */
  reset(): void {
    this.#clearTimer();
    this.#runToken += 1;
    this.#disposed = false;
    this.#config = { ...DEFAULT_SWEEP_CONFIG };
    this.#doubleClickMs = 450;
    this.#clickTest = false;
    this.#loop = false;
    this.#state = 'IDLE';
    this.#mode = 'NONE';
    this.#points = 0;
    this.#target = 0;
    this.#cutoffHz = 0;
    this.#rinOhm = 0;
    this.#routOhm = 0;
    this.#busy = 'none';
    this.#waveSeq = 0;
    this.#sweepIndex = 0;
    this.#sweepPoints = [];
    this.#holdFreqHz = 0;
    this.#holdAsf = 0;
    this.#lastClickMs = null;
    this.#clickCount = 0;
  }

  /** 退出演示模式时调用：停止所有仍在运行的模拟。 */
  dispose(): void {
    this.#clearTimer();
    this.#runToken += 1;
    this.#disposed = true;
    this.#busy = 'none';
    this.#loop = false;
  }

  /** 模拟 KEY1 短按（供界面上的双击测试区联动）。 */
  simulateKeyPress(): void {
    if (!this.#clickTest || this.#disposed) {
      return;
    }

    const now = Date.now();
    this.#clickCount += 1;

    if (this.#lastClickMs === null) {
      this.#lastClickMs = now;
      this.#emit(
        `@CLICK ms=0,thr=${this.#doubleClickMs},ok=0,n=${this.#clickCount},first=1`,
      );
      return;
    }

    const interval = now - this.#lastClickMs;
    const pass = interval <= this.#doubleClickMs;
    this.#lastClickMs = null;
    this.#emit(
      `@CLICK ms=${interval},thr=${this.#doubleClickMs},ok=${pass ? 1 : 0},n=${this.#clickCount},first=0`,
    );
  }

  /** CommandQueue 的写入口：一行命令文本。 */
  write(text: string): void {
    if (this.#disposed) {
      return;
    }

    for (const raw of text.split(/\r?\n/u)) {
      const line = raw.trim();
      if (line.length > 0) {
        this.#handleLine(line);
      }
    }
  }

  #handleLine(line: string): void {
    const [rawTag, ...args] = line.split(/\s+/u);
    const tag = (rawTag ?? '').toUpperCase();

    switch (tag) {
      case '?':
        this.#sendStatus();
        break;
      case 'V':
        this.#send('@VERSION 2019d/demo-ideal');
        break;
      case 'C':
        this.#startWaveform();
        break;
      case 'S':
        this.#startSweep(false);
        break;
      case 'L':
        this.#startSweep(true);
        break;
      case 'A':
        this.#abort();
        break;
      case 'R':
        this.#startResistance(true);
        break;
      case 'O':
        this.#startResistance(false);
        break;
      case 'F':
        this.#startFault();
        break;
      case 'W':
        this.#setConfig(args);
        break;
      case 'D':
        this.#setDoubleClick(args);
        break;
      case 'T':
        this.#setClickTest(args);
        break;
      case 'K':
        this.#setHold(args);
        break;
      default:
        this.#sendErr('CMD');
        break;
    }
  }

  #startWaveform(): void {
    if (this.#rejectIfBusy()) {
      return;
    }

    this.#busy = 'waveform';
    this.#state = 'ACQUIRE';
    this.#mode = 'ACQ';
    this.#points = 0;
    this.#target = DEMO_BASELINE.pointsPerFrame;
    this.#send('@OK C');
    this.#sendStatus();

    this.#waveSeq += 1;
    const frame = buildDemoWaveform(this.#waveSeq);
    let index = 0;
    const chunk = 25;

    const tick = (): void => {
      if (this.#disposed || this.#busy !== 'waveform') {
        return;
      }
      for (
        let sent = 0;
        sent < chunk && index < frame.samples.length;
        sent += 1, index += 1
      ) {
        const sample = frame.samples[index]!;
        this.#emit(`${sample.ch1},${sample.ch2}`);
      }

      if (index < frame.samples.length) {
        this.#timer = setTimeout(tick, 5 * this.#timeScale);
        return;
      }

      this.#points = frame.samples.length;
      this.#busy = 'none';
      this.#state = 'IDLE';
      this.#mode = 'NONE';
      this.#sendStatus(120);
      this.#timer = null;
    };

    this.#timer = setTimeout(tick, 20 * this.#timeScale);
  }

  #startSweep(loop: boolean): void {
    if (this.#rejectIfBusy()) {
      return;
    }

    this.#loop = loop;
    this.#busy = 'sweep';
    this.#mode = 'SWEEP';
    this.#target = this.#config.points;
    this.#points = 0;
    this.#send(loop ? '@OK L' : '@OK S');
    this.#startSweepRun();
  }

  #startSweepRun(): void {
    if (this.#disposed || this.#busy !== 'sweep') {
      return;
    }

    const points = buildDemoSweep(this.#config).points;
    this.#sweepPoints = points;
    this.#sweepIndex = 0;
    this.#points = 0;
    this.#target = points.length;
    this.#state = 'SET_FREQ';
    this.#emit(SWEEP_CSV_HEADER);
    this.#sendStatus();

    // 低频窄带的采样时长可能超过串口组帧超时，模拟固件批量发送。
    const stepMs = Math.min(
      DEFAULT_SWEEP_IDLE_MS / 2,
      (estimateSweepMs(this.#config) * this.#timeScale) / Math.max(1, points.length),
    );

    const tick = (): void => {
      if (this.#disposed || this.#busy !== 'sweep') {
        return;
      }

      if (this.#sweepIndex < points.length) {
        this.#state = this.#sweepIndex % 3 === 0 ? 'SETTLE' : 'ACQUIRE';
        this.#emit(formatSweepPoint(points[this.#sweepIndex]!));
        this.#sweepIndex += 1;
        this.#points = this.#sweepIndex;
        this.#timer = setTimeout(tick, stepMs);
        return;
      }

      const analysis = analyzeSweep(points);
      this.#cutoffHz = analysis.cutoffHz;
      this.#state = 'REPORT';
      this.#sendStatus();

      if (this.#loop) {
        this.#timer = setTimeout(
          () => {
            if (this.#busy === 'sweep' && this.#loop) {
              this.#startSweepRun();
            }
          },
          800 * this.#timeScale,
        );
        return;
      }

      this.#timer = setTimeout(
        () => {
          if (this.#busy === 'sweep') {
            this.#busy = 'none';
            this.#state = 'IDLE';
            this.#mode = 'NONE';
            this.#sendStatus();
          }
        },
        400 * this.#timeScale,
      );
    };

    this.#timer = setTimeout(tick, stepMs);
  }

  #startResistance(isRin: boolean): void {
    if (this.#rejectIfBusy()) {
      return;
    }

    const busy: DemoBusy = isRin ? 'rin' : 'rout';
    this.#busy = busy;
    this.#mode = isRin ? 'RIN' : 'ROUT';
    this.#state = 'SETTLE';
    this.#points = 0;
    this.#target = 0;
    this.#send(isRin ? '@OK R' : '@OK O');
    this.#sendStatus();

    const token = this.#runToken;
    this.#timer = setTimeout(
      () => {
        if (
          this.#disposed ||
          token !== this.#runToken ||
          this.#busy !== busy
        ) {
          return;
        }

        if (isRin) {
          this.#rinOhm = DEMO_BASELINE.rinOhm;
        } else {
          this.#routOhm = DEMO_BASELINE.routOhm;
        }
        this.#state = 'REPORT';
        this.#sendStatus();

        this.#timer = setTimeout(
          () => {
            if (this.#busy === busy) {
              this.#busy = 'none';
              this.#state = 'IDLE';
              this.#mode = 'NONE';
              this.#sendStatus();
            }
          },
          200 * this.#timeScale,
        );
      },
      320 * this.#timeScale,
    );
  }

  #startFault(): void {
    if (this.#rejectIfBusy()) {
      return;
    }

    this.#busy = 'fault';
    this.#mode = 'DIAG';
    this.#state = 'SETTLE';
    this.#rinOhm = DEMO_BASELINE.rinOhm;
    this.#routOhm = DEMO_BASELINE.routOhm;
    this.#points = 0;
    this.#target = DEMO_FAST_SWEEP.points;
    this.#send('@OK F');
    this.#sendStatus();

    const points = buildDemoSweep(DEMO_FAST_SWEEP).points;
    this.#sweepPoints = points;
    this.#sweepIndex = 0;
    this.#emit(SWEEP_CSV_HEADER);

    const tick = (): void => {
      if (this.#disposed || this.#busy !== 'fault') {
        return;
      }

      if (this.#sweepIndex < points.length) {
        this.#state = this.#sweepIndex % 3 === 0 ? 'SETTLE' : 'ACQUIRE';
        this.#emit(formatSweepPoint(points[this.#sweepIndex]!));
        this.#sweepIndex += 1;
        this.#points = this.#sweepIndex;
        this.#timer = setTimeout(tick, 20 * this.#timeScale);
        return;
      }

      const result = diagnoseFault(
        {
          rinOhm: DEMO_BASELINE.rinOhm,
          routOhm: DEMO_BASELINE.routOhm,
          points,
        },
        null,
      );
      if (result !== null) {
        this.#emit(formatFault(result));
      }

      this.#state = 'REPORT';
      this.#cutoffHz = analyzeSweep(points).cutoffHz;
      this.#sendStatus(60);

      this.#timer = setTimeout(
        () => {
          if (this.#busy === 'fault') {
            this.#busy = 'none';
            this.#state = 'IDLE';
            this.#mode = 'NONE';
            this.#sendStatus();
          }
        },
        400 * this.#timeScale,
      );
    };

    this.#timer = setTimeout(tick, 60 * this.#timeScale);
  }

  #abort(): void {
    this.#clearTimer();
    this.#runToken += 1;
    this.#busy = 'none';
    this.#loop = false;
    this.#state = 'IDLE';
    this.#mode = 'NONE';
    this.#send('@OK A');
    this.#sendStatus();
  }

  #setConfig(args: string[]): void {
    if (args.length !== 4) {
      this.#sendErr('ARG');
      return;
    }

    const [fMinHz, fMaxHz, points, settleMs] = args.map((value) =>
      Number(value),
    ) as [number, number, number, number];

    if (
      !Number.isFinite(fMinHz) ||
      !Number.isFinite(fMaxHz) ||
      !Number.isFinite(points) ||
      !Number.isFinite(settleMs)
    ) {
      this.#sendErr('ARG');
      return;
    }

    const config: SweepConfig = {
      fMinHz,
      fMaxHz,
      points: Math.trunc(points),
      settleMs: Math.trunc(settleMs),
    };
    if (validateSweepConfig(config) !== null) {
      this.#sendErr('RANGE');
      return;
    }

    this.#config = config;
    this.#send('@OK W');
    this.#sendStatus();
  }

  #setDoubleClick(args: string[]): void {
    if (args.length !== 1) {
      this.#sendErr('ARG');
      return;
    }

    const value = Number(args[0]);
    if (!Number.isFinite(value)) {
      this.#sendErr('ARG');
      return;
    }

    this.#doubleClickMs = Math.min(
      DOUBLE_CLICK_LIMITS.maxMs,
      Math.max(DOUBLE_CLICK_LIMITS.minMs, Math.round(value)),
    );
    this.#send('@OK D');
    this.#sendStatus();
  }

  #setClickTest(args: string[]): void {
    if (args.length !== 1 || (args[0] !== '0' && args[0] !== '1')) {
      this.#sendErr('ARG');
      return;
    }

    this.#clickTest = args[0] === '1';
    this.#lastClickMs = null;
    this.#clickCount = 0;
    this.#send('@OK T');
    this.#sendStatus();
  }

  #setHold(args: string[]): void {
    if (this.#busy !== 'none') {
      this.#sendErr('BUSY');
      return;
    }
    if (args.length !== 2) {
      this.#sendErr('ARG');
      return;
    }

    const frequency = Number(args[0]);
    const asf = Number(args[1]);
    if (
      !Number.isFinite(frequency) ||
      !Number.isFinite(asf) ||
      frequency <= 0 ||
      asf < 0 ||
      asf > 1023
    ) {
      this.#sendErr('ARG');
      return;
    }

    this.#holdFreqHz = Math.round(frequency);
    this.#holdAsf = Math.round(asf);
    this.#send('@OK K');
    this.#sendStatus();
  }

  #rejectIfBusy(): boolean {
    if (this.#busy === 'none') {
      return false;
    }
    this.#sendErr('BUSY');
    return true;
  }

  #sendStatus(delayMs = 15): void {
    this.#send(this.#statusLine(), delayMs);
  }

  #statusLine(): string {
    return [
      `@STATUS state=${this.#state}`,
      `mode=${this.#mode}`,
      `points=${this.#points}`,
      `target=${this.#target}`,
      `cutoff_hz=${Math.round(this.#cutoffHz)}`,
      `rin_ohm=${Math.round(this.#rinOhm)}`,
      `rout_ohm=${Math.round(this.#routOhm)}`,
      'err=NONE',
      `fmin=${this.#config.fMinHz}`,
      `fmax=${this.#config.fMaxHz}`,
      `cfgpts=${this.#config.points}`,
      `settle=${this.#config.settleMs}`,
      `dbl=${this.#doubleClickMs}`,
      `test=${this.#clickTest ? 1 : 0}`,
      `loop=${this.#loop ? 1 : 0}`,
    ].join(',');
  }

  #sendErr(code: string): void {
    this.#send(`@ERR ${code}`);
  }

  #send(text: string, delayMs = 0): void {
    if (this.#disposed) {
      return;
    }
    if (delayMs <= 0) {
      this.#emit(text);
      return;
    }

    const token = this.#runToken;
    setTimeout(
      () => {
        if (!this.#disposed && token === this.#runToken) {
          this.#emit(text);
        }
      },
      delayMs * this.#timeScale,
    );
  }

  #clearTimer(): void {
    if (this.#timer !== null) {
      clearTimeout(this.#timer);
      this.#timer = null;
    }
  }
}

function formatSweepPoint(point: SweepPoint): string {
  return [
    Math.round(point.freqHz),
    Math.round(point.inputVppMv),
    Math.round(point.outputVppMv),
    point.gainDb.toFixed(2),
    point.phaseDeg.toFixed(1),
  ].join(',');
}

/** 与固件 @FAULT 的 centi-dB 字段一致。 */
function formatFault(result: FaultResult): string {
  const { features } = result;
  return [
    `@FAULT code=${result.code}`,
    `conf=${result.confidence}`,
    `alt=${result.runnerUp}`,
    `altconf=${result.runnerUpConfidence}`,
    `flags=${result.flags}`,
    `rin=${Math.round(features.rinOhm)}`,
    `rout=${Math.round(features.routOhm)}`,
    `mid=${Math.round(features.gainMidDb * 100)}`,
    `shape=${Math.round(features.lowShapeDb * 100)}`,
    `hf=${Math.round(features.hfDroopDb * 100)}`,
    `fl=${Math.round(features.fLowHz)}`,
    `fh=${Math.round(features.fHighHz)}`,
  ].join(',');
}
