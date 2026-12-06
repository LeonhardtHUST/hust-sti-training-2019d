# 上位机 USB CDC 协议

本文定义 PC 上位机与 STM32G474 板载 USB CDC 之间的数据和控制协议。上位机通过浏览器
Web Serial API 直接打开虚拟串口；Node.js 本地服务器只负责托管静态页面，不接触串口。

## 1. 串口参数

| 项 | 值 |
| --- | --- |
| 设备 | STM32 USB CDC（板载 USB-C） |
| VID / PID | `0x0483` / `0x5740` |
| 波特率 | 115200（USB CDC 实际不受波特率影响，按惯例设置） |
| 数据格式 | 8N1，无流控 |
| 文本编码 | ASCII / UTF-8 兼容 |
| 换行 | 设备发送 `\n`；上位机兼容 `\r\n` 和分块到达 |

Web Serial 连接示例：

```ts
const port = await navigator.serial.requestPort({
  filters: [{ usbVendorId: 0x0483, usbProductId: 0x5740 }],
});
await port.open({ baudRate: 115200, dataBits: 8, stopBits: 1, parity: "none" });
```

Windows 需要 Chrome/Edge 89+，页面通过 `http://127.0.0.1` 或 `http://localhost` 访问。
如果设备管理器没有 COM 口，安装 STM32 Virtual COM Port 驱动；连接前关闭 VOFA+、PuTTY
等占用同一串口的程序。

## 2. 软件四：波形帧

固件每次单次采集发送 800 行，每行两个 ADC 原始码值：

```text
ch1,ch2
ch1,ch2
...
```

- 两个字段都是十进制整数，范围 `0..4095`。
- 默认 800 行 = 一帧；每通道 800 点、400 kHz 触发、2.5 µs/点、覆盖 1 kHz 的 2 个周期。
- 没有显式帧头/帧尾；上位机以“连续 800 个 2 字段采样行”为一帧。
- 收到扫频表头、控制行或非法行时，丢弃未完成的半帧。
- 帧与帧之间可以插入 `@` 控制应答；控制行不参与波形计数。

## 3. 软件五：扫频 CSV

固件在扫频完成后发送：

```text
freq_hz,input_vpp_mv,output_vpp_mv,gain_db,phase_deg
100,1234,5678,13.25,45.0
...
```

- 表头固定为 5 个字段。
- 数据行 5 个字段：频率 Hz、输入 Vpp mV、输出 Vpp mV、增益 dB、相位 deg。
- 默认 61 个频点（100 Hz–100 kHz，20 点/十倍频程），但上位机按实际行数解析。
- 扫频结束判定：连续 250 ms 没有新的 5 字段数据行，或收到 2 字段波形行。
- 数值校验：频率 > 0；Vpp ≥ 0；增益/相位必须是有限数。

## 4. 控制命令

### 4.1 主机 → 设备

每条命令一行，以 `\n` 结尾：

| 命令 | 含义 |
| --- | --- |
| `C` | 触发一次单次采集 |
| `S` | 启动一次扫频 |
| `R` | 测量输入电阻 |
| `O` | 测量输出电阻 |
| `A` | 中止当前采集、扫频或电阻测量 |
| `?` | 查询当前状态 |
| `V` | 查询固件版本 |

上位机一次只发一条命令，等待 `@OK` / `@ERR` / `@STATUS` / `@VERSION` 或 1 s 超时；
未收到应答前禁用重复按钮。

### 4.2 设备 → 主机

```text
@OK C
@OK S
@OK R
@OK O
@OK A
@ERR BUSY
@ERR DDS
@ERR SWEEP
@ERR RIN
@ERR ROUT
@ERR ACQ
@ERR SIGNAL
@ERR CMD
@STATUS state=IDLE,mode=SWEEP,points=0,target=0,cutoff_hz=0,rin_ohm=0,rout_ohm=0,err=NONE
@STATUS state=ERROR,mode=SWEEP,points=61,target=61,cutoff_hz=0,rin_ohm=0,rout_ohm=0,err=SIGNAL
@VERSION 2019d/1
```

- `@OK C`：单次采集已启动。
- `@OK S`：扫频已启动。
- `@OK R` / `@OK O`：输入/输出电阻测量已启动。
- `@ERR BUSY`：采集、扫频或电阻测量正在进行，或上一帧尚未取走。
- `@ERR DDS`：AD9959 未就绪（板级引脚未配置或初始化失败）。
- `@ERR SWEEP` / `@ERR RIN` / `@ERR ROUT` / `@ERR ACQ`：对应动作启动失败。
- `@ERR SIGNAL`：测量过程中输入信号缺失或幅度非法。
- `@ERR CMD`：未知命令。
- `@STATUS`：状态、模式、已完成点数、总点数、截止频率、输入电阻、输出电阻、
  错误码；未知数值一律 0。
- `err` 只在测量进入 `ERROR` 时非 `NONE`：
  `NONE` 无错误、`DDS` AD9959 未就绪、`ACQ` 采集启动/取帧失败、
  `TIMEOUT` 单频点采集超时、`SIGNAL` 输入信号缺失或幅度非法、
  `RANGE` 频点范围/数量非法、`UNKNOWN` 未知错误。
- 测量进入 `REPORT` / `ERROR` 时，设备主动发送一次 `@STATUS`，便于上位机不用轮询。
- `@VERSION`：固件标识。

所有控制行以 `@` 开头；波形和 CSV 行不会以 `@` 开头。设备只在主循环中发送应答，
并等待 USB 上一帧发送完成，避免控制行插入波形数据块中间。

## 5. 输入/输出电阻

三板测量链使用 FE_CTRL / BE_CTRL 两个 PhotoMOS 控制脚：

- `R`：先旁路 10k、再串入 10k，用 CH1 两次 Vpp 计算
  `Rin = 10k × Vload / (Vopen − Vload)`。
- `O`：先断开 1k 负载、再接入 1k，用 CH2 两次 Vpp 计算
  `Rout = 1k × (Vopen − Vload) / Vload`。
- 结果在 `@STATUS` 的 `rin_ohm` / `rout_ohm` 字段返回，单位 Ω。
- 默认 DUT 跳线 `H1–H4=2`、`HC1–HC3=2` 时，网表预期约
  `Rin=2.06 kΩ`、`Rout=2.82 kΩ`，仅作实板对照。

接线与极性见 [硬件接线](HARDWARE-WIRING.md)。

## 6. 电压换算

上位机默认换算：

```text
V = code / 4096 × VREF × frontendScale
```

- `VREF` 默认 3.0 V。
- `frontendScale` 默认 1.0；若前端为 10:1 衰减，填 10.0。
- 允许用户在 UI 中修改，用于和固件 `SA_ADC_VREF_V` / `SA_FRONTEND_INPUT_SCALE` 对齐。

## 7. 解析容错

- 跨 USB packet 拼行；兼容 `\r\n`。
- 忽略空行、调试文本和未知 `@` 行。
- 未知控制命令返回 `@ERR CMD`，不崩溃。
- USB 断开时清空半帧、半行和未完成扫频状态。
- 波形/扫频数据不写入 Node 服务端；导出在浏览器内用 Blob 完成。
