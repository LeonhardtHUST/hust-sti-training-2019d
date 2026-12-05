/**
 * 浏览器 Web Serial 封装。
 *
 * 只负责「打开 / 关闭 / 读写 / 拼行」这些传输层工作；协议解析、命令队列和
 * 界面状态都在 app.ts 里。LineSplitter 由外部注入，方便断开时由 app 统一 reset。
 *
 * 注意：navigator.serial.requestPort() 必须在用户手势（点击）中调用。
 */

import { LineSplitter } from '../src/core/index.ts';

export type SerialState =
  | 'idle'
  | 'connecting'
  | 'connected'
  | 'disconnected'
  | 'error';

export type SerialStatus = {
  state: SerialState;
  message: string;
};

export type SerialHandlers = {
  onLine: (line: string) => void;
  onStatusChange: (status: SerialStatus) => void;
  /** 设备拔出、读循环结束等非用户主动关闭时调用。 */
  onDisconnect: (reason: string) => void;
};

export type SerialPortOption = {
  value: string;
  label: string;
};

const STM32_VENDOR_ID = 0x0483;
const STM32_PRODUCT_ID = 0x5740;

const SERIAL_OPTIONS: SerialOptions = {
  baudRate: 115200,
  dataBits: 8,
  stopBits: 1,
  parity: 'none',
  flowControl: 'none',
};

function describeError(error: unknown): string {
  return error instanceof Error ? error.message : String(error);
}

function isAbortError(error: unknown): boolean {
  return error instanceof DOMException && error.name === 'AbortError';
}

function describeOpenError(error: unknown): string {
  if (error instanceof DOMException) {
    switch (error.name) {
      case 'InvalidStateError':
        return '串口已经打开，或仍被其他页面 / 程序占用。请关闭 VOFA+、PuTTY 等程序后重试。';
      case 'NetworkError':
        return '无法打开串口：设备可能已被其他程序占用，或 STM32 VCP 驱动未安装。';
      case 'SecurityError':
        return '浏览器拒绝访问串口：请通过 http://127.0.0.1 或 http://localhost 打开页面。';
      case 'NotFoundError':
        return '串口不存在或已被拔出。';
      default:
        break;
    }
  }
  return `打开串口失败：${describeError(error)}`;
}

function describeRequestError(error: unknown, filtered: boolean): string {
  if (isAbortError(error)) {
    return '已取消串口选择';
  }

  const detail = describeError(error);
  if (filtered) {
    return `未找到或未选择 STM32 虚拟串口（VID 0483 / PID 5740）。请确认 USB 已连接、已安装 STM32 VCP 驱动，或点击“其他串口…”手动选择。（${detail}）`;
  }
  return `未选择串口或选择失败：${detail}`;
}

/** 把串口显示成 USB VID:PID；浏览器不提供 COM 号。 */
export function describePort(port: SerialPort): string {
  const info = port.getInfo();
  if (info.usbVendorId === undefined) {
    return '串口设备';
  }
  const vendor = info.usbVendorId.toString(16).toUpperCase().padStart(4, '0');
  const product = (info.usbProductId ?? 0)
    .toString(16)
    .toUpperCase()
    .padStart(4, '0');
  return `USB ${vendor}:${product}`;
}

export class SerialConnection {
  #splitter: LineSplitter;
  #handlers: SerialHandlers;
  #port: SerialPort | null = null;
  #reader: ReadableStreamDefaultReader<Uint8Array> | null = null;
  #readTask: Promise<void> | null = null;
  #decoder = new TextDecoder();
  #encoder = new TextEncoder();
  #connected = false;
  #closing = false;
  #disconnectNotified = false;
  #portDisconnectHandler: (() => void) | null = null;

  constructor(splitter: LineSplitter, handlers: SerialHandlers) {
    this.#splitter = splitter;
    this.#handlers = handlers;
  }

  static isSupported(): boolean {
    return typeof navigator !== 'undefined' && 'serial' in navigator;
  }

  /** 已授权给本页面的串口，不需要再次弹窗。 */
  static async getPorts(): Promise<SerialPort[]> {
    if (!SerialConnection.isSupported()) {
      return [];
    }
    return navigator.serial.getPorts();
  }

  /**
   * 弹出浏览器串口选择框。
   * @param preferStm32 true 时优先按 0483:5740 过滤；false 时列出全部串口。
   * 用户取消返回 null；找不到匹配设备时抛出带操作提示的错误。
   */
  async requestPort(preferStm32: boolean): Promise<SerialPort | null> {
    if (!SerialConnection.isSupported()) {
      throw new Error(
        '当前浏览器不支持 Web Serial。请使用桌面版 Chrome / Edge，并通过 localhost 或 127.0.0.1 打开页面。',
      );
    }

    try {
      if (preferStm32) {
        return await navigator.serial.requestPort({
          filters: [
            { usbVendorId: STM32_VENDOR_ID, usbProductId: STM32_PRODUCT_ID },
          ],
        });
      }
      return await navigator.serial.requestPort();
    } catch (error) {
      if (isAbortError(error)) {
        return null;
      }
      throw new Error(describeRequestError(error, preferStm32));
    }
  }

  get isConnected(): boolean {
    return this.#connected;
  }

  get port(): SerialPort | null {
    return this.#port;
  }

  async open(port: SerialPort): Promise<void> {
    if (this.#port !== null) {
      await this.close();
    }

    this.#closing = false;
    this.#disconnectNotified = false;
    this.#connected = false;
    this.#decoder = new TextDecoder();
    this.#splitter.reset();
    this.#port = port;

    const onDisconnect = (): void => {
      if (this.#closing) {
        return;
      }
      this.#notifyDisconnect('USB 串口已断开');
    };
    this.#portDisconnectHandler = onDisconnect;
    port.addEventListener('disconnect', onDisconnect);

    this.#emit({ state: 'connecting', message: `正在打开 ${describePort(port)}…` });

    try {
      await port.open(SERIAL_OPTIONS);
    } catch (error) {
      port.removeEventListener('disconnect', onDisconnect);
      this.#portDisconnectHandler = null;
      this.#port = null;
      const message = describeOpenError(error);
      this.#emit({ state: 'error', message });
      throw new Error(message);
    }

    this.#connected = true;
    this.#emit({ state: 'connected', message: `已连接 ${describePort(port)}` });
    this.#readTask = this.#readLoop(port);
    void this.#readTask.catch((error: unknown) => {
      if (!this.#closing) {
        this.#notifyDisconnect(`串口读取任务异常：${describeError(error)}`);
      }
    });
  }

  async write(text: string): Promise<void> {
    const port = this.#port;
    if (!this.#connected || port === null) {
      throw new Error('串口未连接');
    }

    const writable = port.writable;
    if (writable === null) {
      throw new Error('串口写入流不可用');
    }

    const writer = writable.getWriter();
    try {
      await writer.write(this.#encoder.encode(text));
    } finally {
      try {
        writer.releaseLock();
      } catch {
        // 串口在写入过程中断开时 release 可能失败，忽略即可。
      }
    }
  }

  async close(): Promise<void> {
    const port = this.#port;
    if (port === null) {
      this.#connected = false;
      this.#resetBuffers();
      this.#emit({ state: 'idle', message: '未连接' });
      return;
    }

    this.#closing = true;
    this.#connected = false;

    const reader = this.#reader;
    if (reader !== null) {
      try {
        await reader.cancel();
      } catch {
        // 设备已拔出时 cancel 会失败，继续清理。
      }
    }

    const task = this.#readTask;
    if (task !== null) {
      try {
        await task;
      } catch {
        // readLoop 自身已经捕获异常。
      }
    }

    const handler = this.#portDisconnectHandler;
    if (handler !== null) {
      port.removeEventListener('disconnect', handler);
    }
    this.#portDisconnectHandler = null;
    this.#reader = null;
    this.#readTask = null;
    if (this.#port === port) {
      this.#port = null;
    }

    try {
      await port.close();
    } catch {
      // 端口可能已被系统关闭，忽略。
    }

    this.#closing = false;
    this.#resetBuffers();
    this.#emit({ state: 'idle', message: '未连接' });
  }

  /** 丢弃解码器和行缓冲里的残片（断开时 app 也会显式调用 LineSplitter.reset）。 */
  resetBuffers(): void {
    this.#resetBuffers();
  }

  async #readLoop(port: SerialPort): Promise<void> {
    // 让 open() 先保存 #readTask，再开始可能立即失败的读取。
    await Promise.resolve();

    // 连接后立刻断开时，close() 可能已经等在这里；此时不要再拿 reader。
    if (this.#closing) {
      return;
    }

    let reader: ReadableStreamDefaultReader<Uint8Array>;
    try {
      const readable = port.readable;
      if (readable === null) {
        throw new Error('串口可读流不可用');
      }
      reader = readable.getReader();
    } catch (error) {
      this.#notifyDisconnect(`无法读取串口：${describeError(error)}`);
      return;
    }

    this.#reader = reader;
    this.#decoder = new TextDecoder();

    try {
      for (;;) {
        const { value, done } = await reader.read();
        if (done) {
          break;
        }
        if (value !== undefined && value.byteLength > 0) {
          this.#consumeText(this.#decoder.decode(value, { stream: true }));
        }
      }

      this.#consumeText(this.#decoder.decode());
      if (!this.#closing) {
        this.#notifyDisconnect('串口数据流已结束');
      }
    } catch (error) {
      if (!this.#closing) {
        this.#notifyDisconnect(`串口读取失败：${describeError(error)}`);
      }
    } finally {
      try {
        reader.releaseLock();
      } catch {
        // 已经释放或流已关闭时忽略。
      }
      if (this.#reader === reader) {
        this.#reader = null;
      }
    }
  }

  #consumeText(text: string): void {
    if (text.length === 0) {
      return;
    }
    const lines = this.#splitter.push(text);
    for (const line of lines) {
      this.#handlers.onLine(line);
    }
  }

  #notifyDisconnect(reason: string): void {
    if (this.#disconnectNotified) {
      return;
    }
    this.#disconnectNotified = true;
    this.#connected = false;
    this.#emit({ state: 'disconnected', message: reason });
    this.#handlers.onDisconnect(reason);
  }

  #resetBuffers(): void {
    this.#decoder = new TextDecoder();
    this.#splitter.reset();
  }

  #emit(status: SerialStatus): void {
    this.#handlers.onStatusChange(status);
  }
}
