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
  /** 1 kHz 增益，频段未覆盖时为 NaN。 */
  midGainDb: number;
  /** 从 1 kHz 向高频首次达到 midGainDb - 3 dB 的插值频率；未找到为 0。 */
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
      /** 下一次扫频将使用的起始频率；老固件没有该字段时为 0。 */
      fMinHz: number;
      /** 下一次扫频将使用的终止频率；老固件没有该字段时为 0。 */
      fMaxHz: number;
      /** 下一次扫频的总点数；老固件没有该字段时为 0。 */
      configPoints: number;
      /** 每个频点切换后的稳定等待；老固件没有该字段时为 0。 */
      settleMs: number;
      /** 当前双击判定窗口；老固件没有该字段时为 0。 */
      doubleClickMs: number;
      /** 是否处于 KEY1 交互测试模式。 */
      clickTest: boolean;
      /** 是否处于持续扫频模式；老固件没有该字段时为 false。 */
      continuous: boolean;
      raw: string;
    }
  | {
      /** 板载 KEY1 短按事件（测试模式内的实时间隔）。 */
      kind: 'click';
      intervalMs: number;
      thresholdMs: number;
      /** 本次间隔是否落在双击窗口内。 */
      pass: boolean;
      count: number;
      /** 本次是否是测试模式内的第一次短按。 */
      first: boolean;
      raw: string;
    }
  | {
      /** 固件 F 命令的故障诊断结果。 */
      kind: 'fault';
      code: string;
      confidence: number;
      runnerUp: string;
      runnerUpConfidence: number;
      flags: number;
      rinOhm: number;
      routOhm: number;
      gainMidDb: number;
      lowShapeDb: number;
      hfDroopDb: number;
      fLowHz: number;
      fHighHz: number;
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

/** 固定单字符命令；带参数的命令见下方 Command 模板类型。 */
export type SimpleCommand = 'C' | 'S' | 'L' | 'R' | 'O' | 'A' | 'F' | '?' | 'V';

/**
 * 主机可以发送的命令。
 *
 * 单字符命令保持原样；带参数命令用空格分隔，由设备端 host_link 解析：
 *   W <fmin> <fmax> <points> <settle_ms>  运行时扫频参数
 *   K <freq_hz> <asf>                     CH0 保持输出（调试/单次采集前置）
 *   D <ms>                                双击判定窗口
 *   T <0|1>                               进入/退出 KEY1 交互测试
 */
export type Command =
  | SimpleCommand
  | `W ${number} ${number} ${number} ${number}`
  | `K ${number} ${number}`
  | `D ${number}`
  | `T ${0 | 1}`;

/**
 * CommandQueue 的最终结果。
 *
 * 超时、传输失败和设备 `@ERR` 都以 `ok: false` 返回，不抛异常，
 * 方便 UI 统一展示；`message` 在设备明确应答时附带原始解析结果。
 */
export type CommandResult =
  | { ok: true; command: Command; message: ControlMessage }
  | { ok: false; command: Command; error: string; message?: ControlMessage };
