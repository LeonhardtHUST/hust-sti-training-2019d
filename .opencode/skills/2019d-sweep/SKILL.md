---
name: 2019D 自动扫频
description: 通过 USB CDC 自动配置并启动 2019D 扫频，采集 800 点波形，生成 session JSON/CSV/Markdown 报告，并检查 4 点伪象、低频窗口、RIN/ROUT 异常和 C 波形全 0。
---

# 2019D 自动扫频

用于 2019D 简易电路特性测试仪的**可重复扫频 + 波形采集 + 结果分析**。
脚本只通过设备已有的 USB CDC 文本协议工作，不依赖 PlatformIO 或浏览器。

## 何时使用

- 用户要求“自动扫频”“连续采几次”“生成 Bode/波形”“分析这份扫频数据”；
- 需要判断当前扫频数据是否有效（4 点周期、输入 0 mV、截止频率异常、RIN/ROUT 离谱）；
- 需要把一次测量固化成 `session.json`，后续用上位机导入/回放。

## 目录

```text
.opencode/skills/2019d-sweep/
├── SKILL.md
├── scripts/
│   ├── sweep.ps1      # Windows 侧：COM 口收发，写 capture.json / raw.log
│   └── analyze.py     # WSL/Linux 侧：分析并生成 report/session/CSV/SVG
└── references/
    └── protocol.md    # 命令、应答、已知伪象
```

## 工作流

### 1. 找 CDC 串口

设备是 STM32 USB CDC，Windows 下 VID/PID 为 `0483:5740`。在 WSL 里可以先用：

```bash
/mnt/c/Windows/System32/WindowsPowerShell/v1.0/powershell.exe -NoProfile \
  -Command "[System.IO.Ports.SerialPort]::GetPortNames()"
```

或按 VID/PID 查：

```bash
/mnt/c/Windows/System32/WindowsPowerShell/v1.0/powershell.exe -NoProfile \
  -Command "Get-PnpDevice -Class Ports | Where-Object { \$_.InstanceId -like '*VID_0483&PID_5740*' } | Select FriendlyName"
```

**优先显式传 `-Port COMx`**；自动探测在插拔后会残留 PnP 设备，可能选到已失效的端口。

### 2. 采集

在仓库根目录：

```bash
/mnt/c/Windows/System32/WindowsPowerShell/v1.0/powershell.exe -NoProfile \
  -ExecutionPolicy Bypass \
  -File .opencode/skills/2019d-sweep/scripts/sweep.ps1 \
  -Port COM29 \
  -Fmin 1000 -Fmax 100000 -Points 61 -SettleMs 10 \
  -Waveform -Resistance
```

参数：

| 参数 | 默认 | 说明 |
|---|---:|---|
| `-Port` | 自动 | CDC COM 口；建议显式指定 |
| `-Fmin` | 1000 | **默认从 1 kHz 开始**；当前 2 ms 采集窗口在 100 Hz 只有 0.2 周期，100–500 Hz 的 Vpp 不可信 |
| `-Fmax` | 100000 | 终止频率 |
| `-Points` | 61 | 2–128 |
| `-SettleMs` | 10 | 1–200 ms |
| `-Waveform` | 关 | 先发 `K 1000 1023` 保持 DDS，再发 `C` 采 800 点；旧固件不支持 `K` 时可能采到“先衰减后全 0”，分析会标记 |
| `-Resistance` | 关 | 依次发 `R`、`O`；信号不合格时会返回 SIGNAL |
| `-Diagnose` | 关 | 发 `F`；诊断顺序是 RIN → ROUT → 快扫，第一步失败就会停 |

脚本会打印：

```text
OUTDIR=C:\Users\<你>\AppData\Local\Temp\2019d-sweep-<时间>
CAPTURE=...\capture.json
POINTS=61
WAVEFORM=800
STATUS=state=REPORT,mode=SWEEP,...
```

把 `OUTDIR` 从 Windows 路径转成 WSL 路径并复制到仓库：

```bash
cp -r "/mnt/c/Users/<你>/AppData/Local/Temp/2019d-sweep-<时间>" \
  artifacts/2019d-sweep-<时间>
```

### 3. 分析

```bash
python3 .opencode/skills/2019d-sweep/scripts/analyze.py \
  --capture artifacts/2019d-sweep-<时间>/capture.json \
  --out artifacts/2019d-sweep-<时间>/analysis
```

如果只有上位机导出的会话 JSON：

```bash
python3 .opencode/skills/2019d-sweep/scripts/analyze.py \
  --session path/to/session-2019d-....json \
  --out artifacts/2019d-sweep-<时间>/analysis
```

输出：

| 文件 | 内容 |
|---|---|
| `report.md` | 结论、有效性检查、4 点分组、最后 8 点、下一步 |
| `session.json` | 与上位机导出的会话 JSON 同结构，可直接导入 |
| `sweep.csv` | `freq_hz,input_vpp_mv,output_vpp_mv,gain_db,phase_deg` |
| `waveform.csv` | 800 点的码值/电压/时间轴 |
| `bode.svg` / `waveform.svg` | 无依赖 SVG 曲线 |
| `raw.log` | 串口原始应答（由 `sweep.ps1` 生成） |

## 判读阈值

正常态（FE 旁路、BE 空载、DDS 约 0.2 Vpp、1 kHz）参考：

| 项 | 正常 |
|---|---:|
| DUT 输入 | ≈5 mVpp |
| DUT 输出 | ≈805 mVpp |
| 增益 | ≈43.8 dB |
| RIN | ≈2.06 kΩ |
| ROUT | ≈2.82 kΩ |
| 上限截止 | >100 kHz |

分析脚本会重点标记：

- **4 点周期**：`index % 4` 的输入均值出现 `3/1/0/0 mV` 之类的循环；优先查 DDS 的 FTW/IO_UPDATE/CSR/ACR 和 80 MHz 混叠。
- **低频点**：`<500 Hz` 在 2 ms 窗口内不足一个周期，Vpp 随相位变化；扫频先 `Fmin=1000`。
- **输入接近 0**：`<0.5 mV` 的点已经到噪声地板，增益是“输出地板 ÷ 噪声”，会虚高。
- **midGain 依赖噪声点**：全部点最大值与“输入≥0.5 mV”最大值差 >1 dB。
- **截止频率出界**：`cutoff <= Fmin` 或 `>= Fmax`，通常是伪象。
- **RIN/ROUT 离谱**：与 2.06 kΩ / 2.82 kΩ 差一个数量级以上。
- **C 波形全 0**：非零点 <20/800，说明 `C` 采集时 DDS 已关；先发 `K 1000 1023` 再发 `C`，旧固件不支持 `K` 时会返回 `@ERR CMD`。

## 安全与边界

- 12 V 电源限流不要用 0.1/0.3 A；推荐 **0.5–1 A**，先看稳态电流。
- 扫频前确认 DDS CH0 是设定的 1 kHz 正弦；不要用 80 MHz 下的数据做 DUT 判断。
- 烧录/调试时只给 XPulse USB 供电，拔掉 12 V 和模拟板；3V3 必须稳定 3.3 V。
- 脚本只读设备协议，不修改固件；`A` 会中止当前测量并关闭 DDS。
- 不要把 `report.md` 的“自动检查通过”当成 L5 实板验收；它只检查数据形态，不替代示波器/万用表。

## 已知限制

- `C` 本身不打开 DDS；新固件的 `-Waveform` 会先发 `K 1000 1023` 保持输出。旧固件没有 `K`，采到的可能是“先衰减后全 0”；真正的时域波形仍应先用示波器确认。
- 当前固件 `F` 是 RIN → ROUT → 快扫，RIN 失败会直接停；需要先单独跑 `R`/`O`/`S` 定位。
- 脚本的自动端口探测依赖 Windows PnP；插拔后建议显式 `-Port`。
- 分析脚本不依赖 numpy/matplotlib，只生成 SVG；如需 PNG，可后续用浏览器/ImageMagick 转换。
