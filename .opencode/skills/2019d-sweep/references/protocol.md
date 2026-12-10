# 2019D USB CDC 协议速查

设备：STM32G474 + AD9959，USB CDC。

- Windows VID/PID：`0483:5740`
- 串口：115200 8N1，无流控；DTR/RTS 置高
- 文本行以 `\n` 结尾；控制行以 `@` 开头，波形/CSV 行不以 `@` 开头

## 主机 → 设备

| 命令 | 含义 |
|---|---|
| `C` | 单次 ADC 采集，返回 800 行 `ch1,ch2` |
| `S` | 单次扫频，返回 CSV 表头 + 61 行 + `@STATUS state=REPORT` |
| `L` | 持续扫频，直到 `A` |
| `A` | 中止当前采集/扫频/电阻测量，关闭 DDS |
| `R` | 输入电阻：FE 旁路/串 10 kΩ 两次采集 |
| `O` | 输出电阻：BE 空载/接 1 kΩ 两次采集 |
| `F` | 自动诊断：RIN → ROUT → 31 点快扫 → `@FAULT` |
| `?` | 查询 `@STATUS` |
| `V` | 查询 `@VERSION` |
| `W fmin fmax points settle_ms` | 设置下一次扫频参数 |
| `D ms` / `T 0\|1` | 双击窗口 / 按键测试 |
| `K freq_hz asf` | 调试：保持 DDS CH0 输出（测量空闲时），供示波器/`C` 使用 |

## 设备 → 主机

```text
@OK C
@OK K
@ERR BUSY
@STATUS state=REPORT,mode=SWEEP,points=61,target=61,cutoff_hz=0,rin_ohm=2060,rout_ohm=2820,err=NONE,fmin=1000,fmax=100000,cfgpts=61,settle=10,dbl=450,test=0,loop=0
freq_hz,input_vpp_mv,output_vpp_mv,gain_db,phase_deg
1000,5,805,44.13,0.1
...
@VERSION 2019d/1
@FAULT code=NONE,conf=...,alt=...,altconf=...,flags=...
```

- 扫频 CSV 的 `input_vpp_mv` / `output_vpp_mv` 已经除以 CH1/CH2 通道增益（42.67 / 0.25），是 DUT 端电压。
- 800 点波形的 `ch1,ch2` 是 ADC 原始码值（0..4095），换算 `V = code / 4096 * 3.0 * frontendScale`。
- `@STATUS` 的 `err` 只在 ERROR 时非 NONE：`DDS` / `ACQ` / `TIMEOUT` / `SIGNAL` / `RANGE`。
- `@STATUS` 的 `loop=1` 表示持续扫频中。

## 时序与失败点

- `S` 约 `points × (settle_ms + 25 ms)`；61 点/10 ms 约 2.1 s。
- `C` 一帧 800 行，约 10–15 ms；`C` **不打开 DDS**，扫频结束后 DDS 幅度为 0。新固件先发 `K 1000 1023` 保持输出再发 `C`；旧固件没有 `K`，会采到“先衰减后全 0”。
- `R`/`O` 各两次采集，约几十 ms；信号太小或 FE/BE 不切换时返回 `SIGNAL`。
- `F` 的第一步是 **RIN**，固定 1 kHz；RIN 失败会停在第一步，不会进入 ROUT/扫频。
- `L` 的每轮 REPORT 后会自动重启；`A` 停止。

## 已知伪象

1. **4 点周期**：输入 Vpp 按 `index % 4` 出现 `3/1/0/0 mV` 循环，输出 `≈680/170/126/141 mV`；从 1 kHz 开始仍然存在，优先查 DDS 的 FTW/IO_UPDATE/CSR/ACR 和 80 MHz 混叠。
2. **100 Hz 窗口**：2 ms 采集窗口在 100 Hz 只有 0.2 周期，Vpp 随相位变化；扫频先用 `Fmin=1000`。
3. **midGain 虚高**：输入 <0.5 mV 的点用“输出地板 ÷ 噪声输入”算增益，会把 midGain 抬到 50 dB 以上，截止频率落到 Fmin。
4. **RIN/ROUT 离谱**：4 点周期/80 MHz 下 113 Ω/333 Ω 之类的结果无效；先修 DDS。
5. **C 波形全 0**：非零点只有前几个，说明采集时 DDS 已关；先发 `K 1000 1023`，再发 `C`。旧固件不支持 `K` 时会返回 `@ERR CMD`。

## 脚本对应

- `scripts/sweep.ps1`：发 `?/V/W/S/K/C/A/R/O/F`，写 `capture.json` + `raw.log`。
- `scripts/analyze.py`：读 `capture.json` 或上位机 `session.json`，生成 `report.md`、`session.json`、`sweep.csv`、`waveform.csv`、`bode.svg`、`waveform.svg`。
