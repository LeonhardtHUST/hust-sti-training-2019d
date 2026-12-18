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

上位机“单次采集”在 `K 1000 1023` 后等待 10 ms，再发 `C`。收齐波形后发 `R`，
等到 RIN 的 REPORT 后发 `O`。任一步失败即停止，保留已收数据。裸 `C` 仍可独立采波形。
DDS 就绪时，板载 KEY1 短按复用 Ri 的直通帧，再测 Ro，分别上报两次 REPORT。
固件 2019d/2 对任一路至少 90% 样本为 0 或 4095 的单音帧返回 SIGNAL，避免将尖峰拟合为有效正弦。
原始波形仍可导出。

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

- 表头固定为 5 个字段。2019d/2 的两个 Vpp 字段保留三位小数（mV），旧固件按整数 mV 取整。
- 数据行 5 个字段：频率 Hz、输入 Vpp mV、输出 Vpp mV、增益 dB、相位 deg（输出相对输入，−180° 至 +180°）。
- 默认 101 个频点（2 Hz–1 MHz），上位机按实际行数解析；
  上位机可用 `W` 在运行期改成 2–128 点、2 Hz–1 MHz 内的任意对数扫频，
  见 §4.3。
- 扫频结束判定：连续 250 ms 没有新的 5 字段数据行，或收到 2 字段波形行；
  持续扫频时下一轮的表头会先触发上一轮的 `sweep-end`，再开始新一轮。
- 数值校验：频率 > 0；Vpp ≥ 0；增益/相位必须是有限数。

中频取 1 kHz 增益。扫频跨越 1 kHz 且至少三点时保留实测点，否则仅在范围内按
对数频率插值。以中频减 3 dB 为阈值，向两侧分别求 fL、fH。`@STATUS cutoff_hz`
仍表示 fH，0 代表无有效交点。采样限制见 [软件五](software5.md)。

## 4. 控制命令

### 4.1 主机 → 设备

每条命令一行，以 `\n` 结尾：

| 命令 | 含义 |
| --- | --- |
| `C` | 触发一次单次采集 |
| `S` | 启动一次扫频 |
| `L` | 启动持续扫频：按当前参数反复扫频，直到 `A` |
| `R` | 测量输入电阻 |
| `O` | 测量输出电阻 |
| `A` | 中止当前采集、扫频或电阻测量 |
| `?` | 查询当前状态 |
| `V` | 查询固件版本 |
| `W <fmin> <fmax> <points> <settle_ms>` | 设置下一次扫频的参数（§4.3） |
| `D <ms>` | 设置 KEY1 双击判定窗口（§4.4） |
| `T <0\|1>` | 进入 / 退出 KEY1 双击交互测试（§4.4） |
| `F` | 启动一次自动故障诊断：RIN → ROUT → 快速扫频 → `@FAULT`（§4.5） |
| `K <freq_hz> <asf>` | 调试用：保持 DDS CH0 / CH1 以相同的指定频率 / 幅度输出（§4.6） |

上位机一次只发一条命令，等待 `@OK` / `@ERR` / `@STATUS` / `@VERSION` 或 1 s 超时；
未收到应答前禁用重复按钮。设备按命令首字母匹配 `@OK`，例如 `W` 命令的应答是
`@OK W`。

### 4.2 设备 → 主机

```text
@OK C
@OK S
@OK L
@OK R
@OK O
@OK A
@OK W
@OK D
@OK T
@OK F
@OK K
@ERR BUSY
@ERR DDS
@ERR SWEEP
@ERR RIN
@ERR ROUT
@ERR ACQ
@ERR SIGNAL
@ERR CMD
@ERR ARG
@ERR RANGE
@ERR NODATA
@STATUS state=IDLE,mode=SWEEP,points=0,target=0,cutoff_hz=0,rin_ohm=0,rout_ohm=0,err=NONE,fmin=100,fmax=100000,cfgpts=61,settle=10,dbl=450,test=0,loop=0
@STATUS state=RUN,mode=SWEEP,points=12,target=61,cutoff_hz=0,rin_ohm=0,rout_ohm=0,err=NONE,fmin=100,fmax=100000,cfgpts=61,settle=10,dbl=450,test=0,loop=1
@STATUS state=ERROR,mode=SWEEP,points=61,target=61,cutoff_hz=0,rin_ohm=0,rout_ohm=0,err=SIGNAL,fmin=100,fmax=100000,cfgpts=61,settle=10,dbl=450,test=0,loop=0
@CLICK ms=320,thr=450,ok=1,n=2,first=0
@FAULT code=R1S_R2S,conf=65,alt=UNKNOWN,altconf=0,flags=2,rin=16,rout=0,mid=-12000,shape=0,hf=0,fl=0,fh=0
@VERSION 2019d/3
```

- `@OK C`：单次采集已启动。
- `@OK S`：单次扫频已启动。
- `@OK L`：持续扫频已启动；每轮结束后设备自动重新开始，直到收到 `A`。
- `@OK R` / `@OK O`：输入/输出电阻测量已启动。
- `@OK W` / `@OK D` / `@OK T`：对应配置已生效，随后设备会主动再发一条 `@STATUS`。
- `@OK F`：自动诊断序列已启动；最终结果用异步 `@FAULT` 返回（§4.5）。
- `@OK K`：DDS CH0 / CH1 已按指定频率 / 幅度保持输出（§4.6）。
- `@ERR BUSY`：采集、扫频或电阻测量正在进行，或上一帧尚未取走。
- `@ERR DDS`：AD9959 未就绪（板级引脚未配置或初始化失败）。
- `@ERR SWEEP` / `@ERR RIN` / `@ERR ROUT` / `@ERR ACQ`：对应动作启动失败。
- `@ERR SIGNAL`：测量过程中输入信号缺失或幅度非法。
- `@ERR CMD`：未知命令或长行。
- `@ERR ARG`：命令参数数量、格式或取值非法（如 `D 900`、`T 2`、`K 0 1023`、`K 1000 1024`）。
- `@ERR RANGE`：扫频参数超出固件允许范围（见 §4.3）。
- `@ERR NODATA`：`F` 诊断时没有足够的扫频点或电阻结果。
- `@STATUS`：状态、模式、已完成点数、总点数、截止频率、输入电阻、输出电阻、
  错误码、扫频配置、双击窗口与测试模式；未知数值一律 0。
- `err` 只在测量进入 `ERROR` 时非 `NONE`：
  `NONE` 无错误、`DDS` AD9959 未就绪、`ACQ` 采集启动/取帧失败、
  `TIMEOUT` 单频点采集超时、`SIGNAL` 输入信号缺失或幅度非法、
  `RANGE` 频点范围/数量非法、`UNKNOWN` 未知错误。
- 测量进入 `REPORT` / `ERROR` 时，设备主动发送一次 `@STATUS`，便于上位机不用轮询。
- `@FAULT`：故障诊断结果，详见 §4.5。
- `@VERSION`：固件标识。

所有控制行以 `@` 开头；波形和 CSV 行不会以 `@` 开头。设备只在主循环中发送应答，
并等待 USB 上一帧发送完成，避免控制行插入波形数据块中间。

### 4.3 运行时扫频参数 `W`

```text
W <fmin> <fmax> <points> <settle_ms>
例：W 2 1000000 101 10
```

| 参数 | 范围 | 说明 |
| --- | --- | --- |
| `fmin` | 2–1000000 Hz | 起始频率 |
| `fmax` | 2–1000000 Hz，且 > `fmin` | 终止频率 |
| `points` | 2–128 | 总频点数，不得超过可用整数 Hz 数量 |
| `settle_ms` | 5–200 | 每个频点切换后等待稳定的时间 |

- 参数只影响**下一次** `S` 启动的扫频；正在运行的扫频不受影响，此时返回 `@ERR BUSY`。
- 固件还限制 `points × (settle_ms + 25) + Σ ceil(2000 / f)` ≤ 20000 ms，防止一次扫频拖得过久；
  超出返回 `@ERR RANGE`。
- 上位机预设：快速 51 点 / 5 ms、标准 101 点 / 10 ms（默认）、精细 121 点 / 10 ms、
  音频段 100 Hz–20 kHz / 81 点、高频段 1 kHz–1 MHz / 61 点；也可直接填自定义值。
- 配置保存在 RAM，**断电恢复固件默认值 2 Hz–1 MHz / 101 点 / 10 ms**；
  不写 Flash，避免课程调试期间反复擦写。
- `@STATUS` 的 `fmin` / `fmax` / `cfgpts` / `settle` 回读的是待生效配置。

### 4.3.1 持续扫频 `L`

```text
L          使用当前 W 参数反复扫频，直到 A
A          停止持续扫频
```

- 每轮结束时设备发 `@STATUS state=REPORT,...,loop=1`，然后自动从 `fmin` 重新开始；
  不会在两轮之间关闭 DDS，避免输出中断。
- **每轮都会重新发送扫频 CSV 表头和数据行**。上位机收到新表头时结束上一轮、
  开始新一轮；`@STATUS loop=1` 表示循环仍在进行。
- `A` 停止后设备回 `IDLE`，`@STATUS loop=0`，DDS 关闭，FE 回旁路、BE 回断开。
- 持续扫频期间 `S` / `R` / `O` / `F` / `C` 返回 `@ERR BUSY`；`A` 始终可用。
- 任一频点出错（`SIGNAL` / `TIMEOUT` / `DDS` / `ACQ`）会停止循环并进入 `ERROR`，
  排除故障后重新发 `L`。

### 4.4 双击窗口与按键测试 `D` / `T`

```text
D <ms>     设置双击窗口，150–750 ms，默认 450 ms
T 1        进入 KEY1 双击交互测试
T 0        退出测试
```

- `D` 只改变调用方判定双击的窗口，不改变短按 / 长按（1000 ms）本身；
  超出 150–750 ms 返回 `@ERR ARG`。`@STATUS` 的 `dbl` 字段回读当前值。
- `T 1` 要求测量空闲，否则返回 `@ERR BUSY`。测试模式下：
  - KEY1 短按只记录与上一次短按的间隔，不启动采集/扫频；
  - 设备每收到一次短按就发 `@CLICK ms=<间隔>,thr=<窗口>,ok=<0|1>,n=<次数>,first=<0|1>`，
    同时刷新 TFT 测试页；
  - KEY1 长按退出测试，设备回到就绪页并主动发 `@STATUS`；
  - `T 0` 也可由上位机退出。
- `@CLICK` 的 `first=1` 表示测试模式内第一次短按，此时 `ms=0`、`ok=0`。
- 上位机测试区还会用鼠标双击本地测量间隔，便于在没有板子时对照同一挡位。

### 4.5 自动故障诊断 `F`

```text
F
```

设备收到 `F` 后自动执行：

```text
保存当前扫频配置
→ RIN（FE 旁路 / 串 10k）
→ ROUT（BE 空载 / 接 1k）
→ SWEEP（31 点、5 ms，100 Hz–250 kHz，约 1.04 s）
→ 特征提取 + 故障模板评分
→ @FAULT
→ 恢复原扫频配置，@STATUS 回到 IDLE
```

- `@OK F` 只表示诊断序列已启动；最终结果用 `@FAULT` 异步返回。
- 诊断期间其他测量命令返回 `@ERR BUSY`；`A` 或长按 KEY1 可中止并恢复配置。
- 诊断使用的快速扫频参数不会写回用户配置；`@STATUS` 最终仍显示用户原来的
  `fmin` / `fmax` / `cfgpts` / `settle`。
- 诊断前会保存一次正常态基线（RAM），用于 C3 开路/C2 翻倍的相对判断；
  断电丢失。

`@FAULT` 字段：

| 字段 | 含义 |
| --- | --- |
| `code` | 故障码：`NONE`、`R1_OPEN`、`R1_SHORT`、…、`C3_DOUBLE`、`R2O_R4S`、`R1S_R2S`、`UNKNOWN` |
| `conf` | 主候选置信度 0–100 |
| `alt` | 次优候选故障码 |
| `altconf` | 次优候选置信度 0–100 |
| `flags` | 位掩码：1 = C1 翻倍不可观测，2 = 结果歧义，4 = 使用了基线 |
| `rin` / `rout` | 诊断时的 1 kHz 输入/输出电阻，Ω；0 表示未测到 |
| `mid` | 1 kHz 中频增益，0.01 dB 整数（`-5188` = −51.88 dB） |
| `shape` | 低频滚降 `mid − gain(100 Hz)`，0.01 dB |
| `hf` | 高频跌落 `gain(3 kHz) − gain(50 kHz)`，0.01 dB |
| `fl` / `fh` | 低端/高端 −3 dB 频率，Hz；0 表示在扫频范围之外 |

示例：

```text
@FAULT code=R1S_R2S,conf=65,alt=UNKNOWN,altconf=0,flags=2,rin=16,rout=0,mid=-12000,shape=0,hf=0,fl=0,fh=0
```

- `R1S_R2S` 表示 R1 或 R2 短路。自动诊断中 ROUT 两次幅值不能构成有效电阻时继续扫频，结果带 `rout=0`。
- `R2O_R4S` 表示 R2 开路与 R4 短路在当前端口上不可区分；上位机显示为合并项。
- `flags & 1` 时正常结果会附带“C1 翻倍在 100 Hz 以上不可观测”的提示。
- 老固件不认识 `F`，返回 `@ERR CMD`；上位机会退回用当前扫频数据在本机诊断。

算法、模板和不可观测性的理论依据见 [被测放大器分析](DUT-ANALYSIS.md)。

### 4.6 DDS 输出保持 `K`（调试）

```text
K <freq_hz> <asf>
例：K 1000 1023      CH0 / CH1 输出 1 kHz、满量程
    K 10000 512      CH0 / CH1 输出 10 kHz、约半量程
```

| 参数 | 范围 | 说明 |
| --- | --- | --- |
| `freq_hz` | 1–`f_sysclk / 2`（当前 25 MHz × 20 → 250 MHz） | CH0 / CH1 输出频率 |
| `asf` | 0–1023 | 10 位幅度标度；0 关闭输出，1023 满量程 |

- 这是**单点调试命令**：不启动采集、不改变扫频配置、不刷新 `@STATUS`；要求测量空闲，
  否则 `@ERR BUSY`，DDS 未就绪返回 `@ERR DDS`。
- 输出一直保持到下一条 `K`、`A` 或任何 `S/L/R/O/F`。`S/L/R/O/F` 运行时会按测量流程
  改写频率 / 幅度，结束后把 ASF 置 0；`C` 不碰 DDS，因此 `K 1000 1023` 后接 `C`
  可以采到持续的 1 kHz 波形。
- 典型用途：接示波器到 CH0，发 `K 1000 1023`，时基 200 µs/div、AC 耦合、20 MHz
  带宽限制。能看到稳定 1 kHz 正弦，说明 DDS 音调正常；若只有 25/50/80 MHz 等高频
  分量，说明那是参考时钟馈通 / 观察伪象，不是设定频率。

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
