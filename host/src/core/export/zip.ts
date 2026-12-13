/** 浏览器内生成 ZIP32。小型文本文件用 STORE，所有名称和内容均为 UTF-8。 */
const encoder = new TextEncoder();
const crcTable = Uint32Array.from({ length: 256 }, (_, index) => {
  let crc = index;
  for (let bit = 0; bit < 8; bit++) {
    crc = (crc >>> 1) ^ ((crc & 1) ? 0xedb88320 : 0);
  }
  return crc;
});

function crc32(data: Uint8Array): number {
  let crc = 0xffffffff;
  for (const byte of data) crc = (crc >>> 8) ^ crcTable[(crc ^ byte) & 255]!;
  return (crc ^ 0xffffffff) >>> 0;
}

export function zipTextFiles(files: Record<string, string>, exportedAt: string): Uint8Array<ArrayBuffer> {
  const entries = Object.entries(files).map(([name, text]) => ({
    name: encoder.encode(name),
    data: encoder.encode(text),
  }));
  const headers = entries.reduce((n, e) => n + 30 + e.name.length + e.data.length, 0);
  const directory = entries.reduce((n, e) => n + 46 + e.name.length, 0);
  const total = headers + directory + 22;
  if (total > 0xffffffff || entries.length > 0xffff) throw new Error('会话超过 ZIP32 上限');
  const bytes = new Uint8Array(total);
  const view = new DataView(bytes.buffer);
  const u16 = (at: number, value: number) => view.setUint16(at, value, true);
  const u32 = (at: number, value: number) => view.setUint32(at, value, true);

  const date = new Date(exportedAt);
  const year = date.getUTCFullYear();
  const day = year >= 1980 && year <= 2107
    ? ((year - 1980) << 9) | ((date.getUTCMonth() + 1) << 5) | date.getUTCDate()
    : 33; // DOS 日期起点 1980-01-01
  const time = (date.getUTCHours() << 11) | (date.getUTCMinutes() << 5) | (date.getUTCSeconds() >> 1);

  let local = 0;
  let central = headers;
  for (const { name, data } of entries) {
    u32(local, 0x04034b50);
    u16(local + 4, 20);
    u16(local + 6, 0x0800);
    u16(local + 10, time);
    u16(local + 12, day);
    u32(local + 14, crc32(data));
    u32(local + 18, data.length);
    u32(local + 22, data.length);
    u16(local + 26, name.length);
    bytes.set(name, local + 30);
    bytes.set(data, local + 30 + name.length);

    u32(central, 0x02014b50);
    u16(central + 4, 20);
    // 从最低解压版本到额外字段长度，两种记录布局相同。
    bytes.set(bytes.subarray(local + 4, local + 30), central + 6);
    u32(central + 42, local);
    bytes.set(name, central + 46);
    central += 46 + name.length;
    local += 30 + name.length + data.length;
  }
  u32(central, 0x06054b50);
  u16(central + 8, entries.length);
  u16(central + 10, entries.length);
  u32(central + 12, directory);
  u32(central + 16, headers);
  return bytes;
}
