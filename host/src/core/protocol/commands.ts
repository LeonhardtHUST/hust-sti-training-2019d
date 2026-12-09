/**
 * 上位机 -> 设备的文本命令与应答队列。
 *
 * 命令格式见 docs/HOST-PROTOCOL.md：
 *
 *     主机 -> 设备：C / S / L / R / O / A / ? / V、
 *                   W <fmin> <fmax> <points> <settle_ms>、
 *                   D <ms>、T <0|1>，各占一行
 *     设备 -> 主机：@OK C、@ERR BUSY、@STATUS state=...,mode=...,
 *                   points=...,target=...,cutoff_hz=...,rin_ohm=...,
 *                   rout_ohm=...,err=...,fmin=...,fmax=...,cfgpts=...,
 *                   settle=...,dbl=...,test=...,loop=...、
 *                   @CLICK ms=...,thr=...,ok=...,n=...,first=...、@VERSION <id>
 *
 * 设备同一时刻只处理一条命令，因此 CommandQueue 把 send() 串行化：
 * 前一条收到应答（或超时）后才写下一行。
 */

import type { Command, CommandResult, ControlMessage } from '../types.ts';

const DEFAULT_TIMEOUT_MS = 1000;

type ExpectedReply = 'ok' | 'status' | 'version';

type PendingCommand = {
  command: Command;
  expected: ExpectedReply;
  resolve: (result: CommandResult) => void;
  timer: ReturnType<typeof setTimeout> | null;
  settled: boolean;
};

/** 命令首字母（W/D/T 等带参数命令也按首字母匹配 @OK）。 */
function commandTag(command: Command): string {
  return command.trim().split(/\s+/u)[0]?.toUpperCase() ?? '';
}

function expectedReply(command: Command): ExpectedReply {
  switch (commandTag(command)) {
    case '?':
      return 'status';
    case 'V':
      return 'version';
    default:
      return 'ok';
  }
}

/** 编码为设备要求的单行文本（带结尾换行）。 */
export function encodeCommand(command: Command): string {
  return `${command}\n`;
}

function parseCount(value: string | undefined): number {
  if (value === undefined || value.length === 0) {
    return 0;
  }
  const parsed = Number(value);
  return Number.isFinite(parsed) && parsed >= 0 ? Math.trunc(parsed) : 0;
}

function parseCutoff(value: string | undefined): number {
  if (value === undefined || value.length === 0) {
    return 0;
  }
  const parsed = Number(value);
  return Number.isFinite(parsed) && parsed >= 0 ? parsed : 0;
}

/** 允许负数的整数（@FAULT 的 centi-dB 字段）。 */
function parseSigned(value: string | undefined): number {
  if (value === undefined || value.length === 0) {
    return 0;
  }
  const parsed = Number(value);
  return Number.isFinite(parsed) ? Math.trunc(parsed) : 0;
}

function normalizeStatusKey(key: string): string {
  return key.trim().toLowerCase().replaceAll('_', '');
}

function parseStatus(body: string, raw: string): ControlMessage {
  const status: {
    state?: string;
    mode?: string;
    points?: number;
    target?: number;
    cutoffHz?: number;
    rinOhm?: number;
    routOhm?: number;
    error?: string;
    fMinHz?: number;
    fMaxHz?: number;
    configPoints?: number;
    settleMs?: number;
    doubleClickMs?: number;
    clickTest?: boolean;
    continuous?: boolean;
  } = {};

  // 固件实际格式：state=IDLE,mode=SWEEP,points=0,target=0,cutoff_hz=0,
  // rin_ohm=0,rout_ohm=0,err=NONE,fmin=100,fmax=100000,cfgpts=61,
  // settle=10,dbl=450,test=0
  // 同时容忍用空格分隔的 key=value，以及纯位置参数 "@STATUS IDLE 0 0 0"。
  const tokens = body.split(/[,\s]+/u).filter((token) => token.length > 0);

  if (tokens.some((token) => token.includes('='))) {
    for (const token of tokens) {
      const equals = token.indexOf('=');
      if (equals < 0) {
        continue;
      }
      const key = normalizeStatusKey(token.slice(0, equals));
      const value = token.slice(equals + 1).trim();

      if (key === 'state') {
        status.state = value;
      } else if (key === 'mode') {
        status.mode = value;
      } else if (key === 'points') {
        status.points = parseCount(value);
      } else if (key === 'target') {
        status.target = parseCount(value);
      } else if (key === 'cutoffhz' || key === 'cutoff') {
        status.cutoffHz = parseCutoff(value);
      } else if (key === 'rinohm' || key === 'rin') {
        status.rinOhm = parseCutoff(value);
      } else if (key === 'routohm' || key === 'rout') {
        status.routOhm = parseCutoff(value);
      } else if (key === 'err' || key === 'error') {
        status.error = value.length > 0 ? value.toUpperCase() : 'NONE';
      } else if (key === 'fmin' || key === 'fminhz') {
        status.fMinHz = parseCutoff(value);
      } else if (key === 'fmax' || key === 'fmaxhz') {
        status.fMaxHz = parseCutoff(value);
      } else if (key === 'cfgpts' || key === 'configpoints') {
        status.configPoints = parseCount(value);
      } else if (key === 'settle' || key === 'settlems') {
        status.settleMs = parseCount(value);
      } else if (key === 'dbl' || key === 'dblms' || key === 'doubleclick') {
        status.doubleClickMs = parseCount(value);
      } else if (key === 'test' || key === 'clicktest') {
        status.clickTest = parseCount(value) > 0;
      } else if (key === 'loop' || key === 'continuous') {
        status.continuous = parseCount(value) > 0;
      }
    }
  } else {
    const [state, points, target, cutoffHz] = tokens;
    if (state !== undefined) {
      status.state = state;
    }
    status.points = parseCount(points);
    status.target = parseCount(target);
    status.cutoffHz = parseCutoff(cutoffHz);
  }

  return {
    kind: 'status',
    state: status.state ?? 'UNKNOWN',
    mode: status.mode !== undefined && status.mode.length > 0 ? status.mode : 'UNKNOWN',
    points: status.points ?? 0,
    target: status.target ?? 0,
    cutoffHz: status.cutoffHz ?? 0,
    rinOhm: status.rinOhm ?? 0,
    routOhm: status.routOhm ?? 0,
    error: status.error ?? 'NONE',
    fMinHz: status.fMinHz ?? 0,
    fMaxHz: status.fMaxHz ?? 0,
    configPoints: status.configPoints ?? 0,
    settleMs: status.settleMs ?? 0,
    doubleClickMs: status.doubleClickMs ?? 0,
    clickTest: status.clickTest ?? false,
    continuous: status.continuous ?? false,
    raw,
  };
}

/** 解析 "@CLICK ms=420,thr=450,ok=1,n=2,first=0"。 */
function parseClick(body: string, raw: string): ControlMessage {
  const fields: Record<string, string> = {};
  for (const token of body.split(/[,\s]+/u)) {
    const equals = token.indexOf('=');
    if (equals > 0) {
      fields[normalizeStatusKey(token.slice(0, equals))] = token
        .slice(equals + 1)
        .trim();
    }
  }

  return {
    kind: 'click',
    intervalMs: parseCount(fields['ms'] ?? fields['interval']),
    thresholdMs: parseCount(fields['thr'] ?? fields['threshold']),
    pass: parseCount(fields['ok'] ?? fields['pass']) > 0,
    count: parseCount(fields['n'] ?? fields['count']),
    first: parseCount(fields['first']) > 0,
    raw,
  };
}

/** 解析 "@FAULT code=R1_OPEN,conf=92,alt=R4_OPEN,altconf=89,..."。 */
function parseFault(body: string, raw: string): ControlMessage {
  const fields: Record<string, string> = {};
  for (const token of body.split(/[,\s]+/u)) {
    const equals = token.indexOf('=');
    if (equals > 0) {
      fields[normalizeStatusKey(token.slice(0, equals))] = token
        .slice(equals + 1)
        .trim();
    }
  }

  const scale = (key: string): number => parseSigned(fields[key]) / 100;

  return {
    kind: 'fault',
    code: (fields['code'] ?? 'UNKNOWN').toUpperCase(),
    confidence: parseCount(fields['conf']),
    runnerUp: (fields['alt'] ?? 'UNKNOWN').toUpperCase(),
    runnerUpConfidence: parseCount(fields['altconf']),
    flags: parseCount(fields['flags']),
    rinOhm: parseCount(fields['rin']),
    routOhm: parseCount(fields['rout']),
    gainMidDb: scale('mid'),
    lowShapeDb: scale('shape'),
    hfDroopDb: scale('hf'),
    fLowHz: parseCount(fields['fl']),
    fHighHz: parseCount(fields['fh']),
    raw,
  };
}

/** 解析一条设备控制行；非 `@` 行或未知标签返回 unknown。 */
export function parseControlLine(line: string): ControlMessage {
  const raw = line.trim();
  if (!raw.startsWith('@')) {
    return { kind: 'unknown', raw };
  }

  const body = raw.slice(1).trim();
  if (body.length === 0) {
    return { kind: 'unknown', raw };
  }

  const firstSpace = body.search(/\s/u);
  const tag = (firstSpace < 0 ? body : body.slice(0, firstSpace)).toUpperCase();
  const rest = firstSpace < 0 ? '' : body.slice(firstSpace).trim();

  switch (tag) {
    case 'OK':
      return {
        kind: 'ok',
        command: rest.split(/\s+/u)[0]?.toUpperCase() ?? '',
        raw,
      };
    case 'ERR':
      return { kind: 'error', code: rest.length > 0 ? rest : 'ERROR', raw };
    case 'STATUS':
      return parseStatus(rest, raw);
    case 'CLICK':
      return parseClick(rest, raw);
    case 'FAULT':
      return parseFault(rest, raw);
    case 'VERSION':
      return { kind: 'version', version: rest.length > 0 ? rest : 'unknown', raw };
    default:
      return { kind: 'unknown', raw };
  }
}

/** 浏览器 Web Serial 的写入抽象；测试可注入 fake transport。 */
export interface CommandTransport {
  write(text: string): Promise<void>;
}

function describeError(error: unknown): string {
  return error instanceof Error ? error.message : String(error);
}

export class CommandQueue {
  #transport: CommandTransport;
  #timeoutMs: number;
  #active: PendingCommand | null = null;
  #queue: PendingCommand[] = [];

  constructor(transport: CommandTransport, options: { timeoutMs?: number } = {}) {
    const timeoutMs = options.timeoutMs ?? DEFAULT_TIMEOUT_MS;
    this.#transport = transport;
    this.#timeoutMs =
      Number.isFinite(timeoutMs) && timeoutMs > 0 ? timeoutMs : DEFAULT_TIMEOUT_MS;
  }

  /**
   * 排入一条命令。返回的 Promise 总是 resolve：
   * 成功、设备 @ERR、超时、写失败都通过 CommandResult.ok 区分。
   */
  send(command: Command): Promise<CommandResult> {
    return new Promise<CommandResult>((resolve) => {
      this.#queue.push({
        command,
        expected: expectedReply(command),
        resolve,
        timer: null,
        settled: false,
      });
      this.#pump();
    });
  }

  /**
   * 尝试消费一条控制行。
   * @returns true 表示该行是本队列当前等待的应答；false 表示应交给 UI 展示。
   */
  handleLine(line: string): boolean {
    const trimmed = line.trim();
    if (!trimmed.startsWith('@')) {
      return false;
    }

    const message = parseControlLine(trimmed);
    if (message.kind === 'unknown') {
      return false;
    }

    const active = this.#active;
    if (active === null || active.settled) {
      return false;
    }

    if (message.kind === 'error') {
      this.#settle(active, {
        ok: false,
        command: active.command,
        error: message.code.length > 0 ? message.code : 'error',
        message,
      });
      return true;
    }

    switch (active.expected) {
      case 'ok':
        if (message.kind !== 'ok') {
          return false;
        }
        // 固件总会带命令字母；若带了就必须匹配，避免把超时后迟到的
        // "@OK S" 当成当前 C 命令的应答。
        if (
          message.command.length > 0 &&
          message.command.toUpperCase() !== commandTag(active.command)
        ) {
          return false;
        }
        break;
      case 'status':
        if (message.kind !== 'status') {
          return false;
        }
        break;
      case 'version':
        if (message.kind !== 'version') {
          return false;
        }
        break;
    }

    this.#settle(active, { ok: true, command: active.command, message });
    return true;
  }

  /** 取消正在等待和排队的所有命令（USB 断开 / 页面重置时调用）。 */
  cancelAll(reason = 'cancelled'): void {
    const entries = this.#active === null ? [...this.#queue] : [this.#active, ...this.#queue];
    this.#active = null;
    this.#queue = [];

    for (const entry of entries) {
      if (entry.settled) {
        continue;
      }
      entry.settled = true;
      if (entry.timer !== null) {
        clearTimeout(entry.timer);
        entry.timer = null;
      }
      entry.resolve({
        ok: false,
        command: entry.command,
        error: reason,
      });
    }
  }

  #pump(): void {
    if (this.#active !== null || this.#queue.length === 0) {
      return;
    }

    const entry = this.#queue.shift()!;
    this.#active = entry;
    entry.timer = setTimeout(() => {
      if (entry.settled) {
        return;
      }
      this.#settle(entry, {
        ok: false,
        command: entry.command,
        error: `timeout after ${this.#timeoutMs}ms`,
      });
    }, this.#timeoutMs);

    let writeResult: Promise<void>;
    try {
      writeResult = this.#transport.write(encodeCommand(entry.command));
    } catch (error) {
      this.#settle(entry, {
        ok: false,
        command: entry.command,
        error: describeError(error),
      });
      return;
    }

    void writeResult.catch((error: unknown) => {
      if (!entry.settled) {
        this.#settle(entry, {
          ok: false,
          command: entry.command,
          error: describeError(error),
        });
      }
    });
  }

  #settle(entry: PendingCommand, result: CommandResult): void {
    if (entry.settled) {
      return;
    }

    entry.settled = true;
    if (entry.timer !== null) {
      clearTimeout(entry.timer);
      entry.timer = null;
    }

    const wasActive = this.#active === entry;
    if (wasActive) {
      this.#active = null;
    }
    entry.resolve(result);

    if (wasActive) {
      this.#pump();
    }
  }
}
