/**
 * 上位机共享核心的数据类型。
 *
 * 这些类型同时被浏览器 UI、Node 测试和后续工具使用，保持只读语义：
 * 解析器负责创建对象，UI 只消费，不原地修改。
 */

/** 一帧里的一个采样点，两个字段都是 ADC 原始码值（0..4095）。 */
export type Sample = {
  ch1: number;
  ch2: number;
};

/** 由连续 samplesPerFrame 个 Sample 拼成的一帧波形。 */
export type WaveformFrame = {
  /** 从 1 开始递增的帧序号。 */
  seq: number;
  /** 收满整帧时的本地时间（Date.now()，毫秒）。 */
  receivedAt: number;
  samples: Sample[];
};

/** 扫频 CSV 的一个数据点。 */
export type SweepPoint = {
  freqHz: number;
  inputVppMv: number;
  outputVppMv: number;
  gainDb: number;
  phaseDeg: number;
};

/** 一次完整扫频的结果。 */
export type SweepResult = {
  /** 从 1 开始递增的扫频序号。 */
  seq: number;
  /** 判定本次扫频结束时的本地时间（Date.now()，毫秒）。 */
  receivedAt: number;
  points: SweepPoint[];
  /** 所有频点增益的最大值。 */
  midGainDb: number;
  /** 首次低于 midGainDb - 3 dB 的插值频率；未找到为 0。 */
  cutoffHz: number;
};

/** 设备端以 `@` 开头的控制应答。 */
export type ControlMessage =
  | { kind: 'ok'; command: string; raw: string }
  | { kind: 'error'; code: string; raw: string }
  | {
      kind: 'status';
      state: string;
      mode: string;
      points: number;
      target: number;
      cutoffHz: number;
      rinOhm: number;
      routOhm: number;
      /** 错误码 NONE / DDS / ACQ / TIMEOUT / SIGNAL / RANGE。 */
      error: string;
      raw: string;
    }
  | { kind: 'version'; version: string; raw: string }
  | { kind: 'unknown'; raw: string };

/** ProtocolRouter 对一行文本的分流结果。 */
export type RoutingEvent =
  | { type: 'sample'; sample: Sample }
  | { type: 'waveform'; frame: WaveformFrame }
  | { type: 'sweep-header' }
  | { type: 'sweep-point'; point: SweepPoint }
  | { type: 'sweep-end'; result: SweepResult }
  | { type: 'control'; message: ControlMessage }
  | { type: 'ignored'; line: string };

/** 主机可以发送的单字符命令。 */
export type Command = 'C' | 'S' | 'R' | 'O' | 'A' | '?' | 'V';

/**
 * CommandQueue 的最终结果。
 *
 * 超时、传输失败和设备 `@ERR` 都以 `ok: false` 返回，不抛异常，
 * 方便 UI 统一展示；`message` 在设备明确应答时附带原始解析结果。
 */
export type CommandResult =
  | { ok: true; command: Command; message: ControlMessage }
  | { ok: false; command: Command; error: string; message?: ControlMessage };
