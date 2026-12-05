/**
 * 2019D 上位机本地静态服务器。
 *
 * 职责只有两个：
 *   1. 托管 host/web/ 下的浏览器 UI；
 *   2. 把 host/src/ 下的 TypeScript 按请求实时去类型后作为 ES Module 返回，
 *      让浏览器可以直接 import 共享核心，无需构建步骤。
 *
 * 串口由浏览器 Web Serial 直接访问，Node 侧不接触 USB / serialport。
 *
 * 启动：
 *   node --experimental-strip-types src/server.ts --port 8080 --open
 */

import { spawn } from 'node:child_process';
import { readFile } from 'node:fs/promises';
import { createServer, type IncomingMessage, type ServerResponse } from 'node:http';
import { stripTypeScriptTypes } from 'node:module';
import * as path from 'node:path';
import { parseArgs } from 'node:util';

const HOST_ROOT = path.resolve(import.meta.dirname, '..');
const WEB_ROOT = path.join(HOST_ROOT, 'web');
const SRC_ROOT = path.join(HOST_ROOT, 'src');
const VENDOR_ROOT = path.join(HOST_ROOT, 'node_modules', 'uplot', 'dist');

const VENDOR_FILES: ReadonlyMap<string, string> = new Map([
  ['/vendor/uplot.js', path.join(VENDOR_ROOT, 'uPlot.iife.min.js')],
  ['/vendor/uplot.css', path.join(VENDOR_ROOT, 'uPlot.min.css')],
]);

const MIME_TYPES: Readonly<Record<string, string>> = {
  '.html': 'text/html; charset=utf-8',
  '.htm': 'text/html; charset=utf-8',
  '.css': 'text/css; charset=utf-8',
  '.js': 'text/javascript; charset=utf-8',
  '.mjs': 'text/javascript; charset=utf-8',
  '.ts': 'text/javascript; charset=utf-8',
  '.json': 'application/json; charset=utf-8',
  '.map': 'application/json; charset=utf-8',
  '.svg': 'image/svg+xml',
  '.png': 'image/png',
  '.ico': 'image/x-icon',
  '.txt': 'text/plain; charset=utf-8',
  '.woff2': 'font/woff2',
};

const HELP_TEXT = `2019D 上位机静态服务器

用法：
  node --experimental-strip-types src/server.ts [选项]

选项：
  --port <端口>   监听端口，默认 8080；0 表示随机端口
  --host <地址>   监听地址，默认 127.0.0.1
  --open          启动后用系统浏览器打开页面
  --help, -h      显示本帮助

页面：
  http://127.0.0.1:8080/           host/web/index.html
  http://127.0.0.1:8080/src/...    host/src 下的 TypeScript（实时去类型）
`;

type StaticPayload = {
  body: string | Buffer;
  contentType: string;
};

function isMissingFile(error: unknown): boolean {
  const code = (error as NodeJS.ErrnoException).code;
  return code === 'ENOENT' || code === 'ENOTDIR' || code === 'EISDIR';
}

async function readStaticFile(filePath: string): Promise<StaticPayload | null> {
  let data: Buffer;
  try {
    data = await readFile(filePath);
  } catch (error) {
    if (isMissingFile(error)) {
      return null;
    }
    throw error;
  }

  const extension = path.extname(filePath).toLowerCase();
  if (extension === '.ts' || extension === '.mts') {
    const code = stripTypeScriptTypes(data.toString('utf8'), { mode: 'strip' });
    return {
      body: code,
      contentType: 'text/javascript; charset=utf-8',
    };
  }

  return {
    body: data,
    contentType: MIME_TYPES[extension] ?? 'application/octet-stream',
  };
}

function sendText(
  response: ServerResponse,
  status: number,
  text: string,
  extraHeaders: Record<string, string> = {},
): void {
  const body = Buffer.from(text, 'utf8');
  response.writeHead(status, {
    'Content-Type': 'text/plain; charset=utf-8',
    'Content-Length': body.byteLength,
    'Cache-Control': 'no-store',
    ...extraHeaders,
  });
  response.end(body);
}

async function serveFile(
  request: IncomingMessage,
  response: ServerResponse,
  filePath: string,
): Promise<void> {
  let payload: StaticPayload | null;
  try {
    payload = await readStaticFile(filePath);
  } catch (error) {
    console.error(`读取文件失败：${filePath}`, error);
    sendText(response, 500, 'Internal Server Error');
    return;
  }

  if (payload === null) {
    sendText(response, 404, 'Not Found');
    return;
  }

  const length =
    typeof payload.body === 'string'
      ? Buffer.byteLength(payload.body, 'utf8')
      : payload.body.byteLength;

  response.writeHead(200, {
    'Content-Type': payload.contentType,
    'Content-Length': length,
    'Cache-Control': 'no-store',
    'X-Content-Type-Options': 'nosniff',
  });

  if (request.method === 'HEAD') {
    response.end();
    return;
  }
  response.end(payload.body);
}

/**
 * 把 URL 路径安全地解析到 root 之内。
 * 返回 null 表示路径穿越 / 非法路径。
 */
function resolveInside(root: string, requestPath: string): string | null {
  const relative = requestPath.replace(/^[/\\]+/u, '');
  const resolved = path.resolve(root, relative);
  const inside = path.relative(root, resolved);

  if (inside === '') {
    return resolved;
  }
  if (inside === '..' || inside.startsWith(`..${path.sep}`) || path.isAbsolute(inside)) {
    return null;
  }
  return resolved;
}

async function handleRequest(
  request: IncomingMessage,
  response: ServerResponse,
): Promise<void> {
  if (request.method !== 'GET' && request.method !== 'HEAD') {
    sendText(response, 405, 'Method Not Allowed', { Allow: 'GET, HEAD' });
    return;
  }

  let url: URL;
  try {
    url = new URL(request.url ?? '/', 'http://127.0.0.1');
  } catch {
    sendText(response, 400, 'Bad Request');
    return;
  }

  let pathname: string;
  try {
    pathname = decodeURIComponent(url.pathname);
  } catch {
    sendText(response, 400, 'Bad Request');
    return;
  }

  if (pathname.includes('\0')) {
    sendText(response, 400, 'Bad Request');
    return;
  }

  const vendorFile = VENDOR_FILES.get(pathname);
  if (vendorFile !== undefined) {
    await serveFile(request, response, vendorFile);
    return;
  }

  if (pathname === '/' || pathname === '') {
    await serveFile(request, response, path.join(WEB_ROOT, 'index.html'));
    return;
  }

  // /src/... -> host/src/...（浏览器直接加载共享核心）
  if (pathname.startsWith('/src/')) {
    const filePath = resolveInside(SRC_ROOT, pathname.slice('/src'.length));
    if (filePath === null) {
      sendText(response, 404, 'Not Found');
      return;
    }
    await serveFile(request, response, filePath);
    return;
  }

  // /web/... 是对 host/web 的显式映射，便于 UI 用绝对 URL 引用静态资源。
  if (pathname.startsWith('/web/')) {
    const filePath = resolveInside(WEB_ROOT, pathname.slice('/web'.length));
    if (filePath === null) {
      sendText(response, 404, 'Not Found');
      return;
    }
    await serveFile(request, response, filePath);
    return;
  }

  const filePath = resolveInside(WEB_ROOT, pathname);
  if (filePath === null) {
    sendText(response, 404, 'Not Found');
    return;
  }
  await serveFile(request, response, filePath);
}

function formatUrl(host: string, port: number): string {
  const displayHost = host === '0.0.0.0' || host === '::' ? '127.0.0.1' : host;
  const bracketed = displayHost.includes(':') ? `[${displayHost}]` : displayHost;
  return `http://${bracketed}:${port}/`;
}

function openBrowser(url: string): void {
  const platform = process.platform;
  const command = platform === 'win32' ? 'cmd' : platform === 'darwin' ? 'open' : 'xdg-open';
  const args = platform === 'win32' ? ['/c', 'start', '', url] : [url];

  try {
    const child = spawn(command, args, {
      detached: true,
      stdio: 'ignore',
      windowsHide: true,
    });
    child.on('error', (error) => {
      console.warn(`无法自动打开浏览器（${command}）：${error.message}`);
    });
    child.unref();
  } catch (error) {
    console.warn('无法自动打开浏览器：', error);
  }
}

async function main(): Promise<void> {
  let parsed;
  try {
    parsed = parseArgs({
      options: {
        port: { type: 'string', default: '8080' },
        host: { type: 'string', default: '127.0.0.1' },
        open: { type: 'boolean', default: false },
        help: { type: 'boolean', short: 'h', default: false },
      },
      allowPositionals: false,
      strict: true,
    });
  } catch (error) {
    console.error(error instanceof Error ? error.message : String(error));
    console.error(HELP_TEXT);
    process.exitCode = 1;
    return;
  }

  if (parsed.values.help) {
    console.log(HELP_TEXT);
    return;
  }

  const host = parsed.values.host.trim();
  if (host.length === 0) {
    console.error('--host 不能为空');
    process.exitCode = 1;
    return;
  }

  const portText = parsed.values.port.trim();
  const port = Number(portText);
  if (!/^\d+$/u.test(portText) || port > 65535) {
    console.error(`端口非法：${parsed.values.port}`);
    process.exitCode = 1;
    return;
  }

  const server = createServer((request, response) => {
    void handleRequest(request, response).catch((error: unknown) => {
      console.error('请求处理失败：', error);
      if (response.headersSent) {
        response.destroy();
      } else {
        sendText(response, 500, 'Internal Server Error');
      }
    });
  });

  server.on('error', (error) => {
    console.error(`服务器启动失败：${error.message}`);
    process.exitCode = 1;
  });

  server.listen(port, host, () => {
    const address = server.address();
    const actualPort =
      address !== null && typeof address === 'object' ? address.port : port;
    const url = formatUrl(host, actualPort);

    console.log(`2019D 上位机已启动：${url}`);
    console.log(`  页面目录：${WEB_ROOT}`);
    console.log(`  共享核心：${SRC_ROOT}（.ts 请求实时去类型）`);

    if (parsed.values.open) {
      openBrowser(url);
    }
  });
}

void main();
