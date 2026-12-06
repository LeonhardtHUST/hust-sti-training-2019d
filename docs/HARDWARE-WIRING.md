# AD9959 与三板测量接线

本文记录已确认的 AD9959 模块、XPulse P3 排针和三板（前端 / 9013 DUT / 后端）接线。
引脚来源：

- AD9959 模块原理图：`AD9959原理图.pdf`（P2 控制排针）
- XPulse 原理图：`docs/XPulse/原理图 & 封装/原理图 STM32G474VET6.pdf`（P2/P3 排针）
- 三板模拟网表：`system_3board.cir`

## 1. AD9959 模块 P2 控制口

模块 P2 为 2×7 排针。单频点、2-wire 模式下的接法：

| P2 脚 | 信号 | 接到 |
| --- | --- | --- |
| 1 | P0 | GND |
| 2 | GND | GND |
| 3 | P1 | GND |
| 4 | PDC | GND（正常工作） |
| 5 | P2 | GND |
| 6 | REST | XPulse PD4 |
| 7 | P3 | GND |
| 8 | I/O_UPDATE | XPulse PD3 |
| 9 | SDIO0 | XPulse PD0 |
| 10 | CS | XPulse PD2 |
| 11 | SDIO1 | GND |
| 12 | SCLK | XPulse PD1 |
| 13 | SDIO2 | GND |
| 14 | SDIO3 | GND |

- 模块 J1 为 5V 电源输入，最大约 400 mA。
- 板载 25 MHz 晶振，PLL ×20 → 500 MSPS。
- CH0（J2 SMA）接三板前端 RF1；CH1–CH3 可空置。
- P2 信号为 3.3V 逻辑；模块自身产生 3.3V/1.8V，不需要从 P2 供电。

## 2. XPulse P3 排针

| P3 脚 | MCU | 用途 |
| --- | --- | --- |
| 27 | PD0 | AD9959 SDIO0 |
| 28 | PD1 | AD9959 SCLK |
| 25 | PD2 | AD9959 CS |
| 26 | PD3 | AD9959 I/O_UPDATE |
| 23 | PD4 | AD9959 RESET |
| 24 | PD5 | FE_CTRL |
| 22 | PD6 | BE_CTRL |
| 21 | PD7 | 备用 |
| 2 | GND | 模块/三板公共地 |
| 41/43 | 5V | 模块 J1（建议外部 5V 或确认 USB 5V 余量） |

PD0–PD7 在 XPulse 原理图中直接引到 P3，未与屏幕 FPC1、QSPI、USB、USART、ADC 复用。

## 3. 三板控制

### FE_CTRL（PD5）

- 高电平：PhotoMOS 闭合，前端 10k 串联电阻被旁路。
- 低电平：PhotoMOS 断开，10k 串联电阻插入。
- 控制端对应前端板 H1.3；H1.1/H1.2 接 GND。

### BE_CTRL（PD6）

- 高电平：PhotoMOS 闭合，后端 1k 负载接入。
- 低电平：PhotoMOS 断开，1k 负载断开。
- 控制端对应后端板 H1.3；H1.1/H1.2 接 GND。

## 4. 测量流程

### 输入电阻

1. `FE_CTRL=1`、`BE_CTRL=0`，DDS 输出 1 kHz，测 CH1 的 `Vin_open`。
2. `FE_CTRL=0`、`BE_CTRL=0`，测 CH1 的 `Vin_loaded`。
3. `Rin = 10k × Vin_loaded / (Vin_open − Vin_loaded)`。

### 输出电阻

1. `FE_CTRL=1`、`BE_CTRL=0`，测 CH2 的 `Vout_open`。
2. `FE_CTRL=1`、`BE_CTRL=1`，测 CH2 的 `Vout_loaded`。
3. `Rout = 1k × (Vout_open − Vout_loaded) / Vout_loaded`。

### 增益 / 幅频

- `FE_CTRL=1`、`BE_CTRL=0`。
- CH1 为 DUT 输入，CH2 为 DUT 输出。
- 前端 CH1 通道增益约 `42.67`，后端 CH2 通道增益约 `0.25`。
- 真实 DUT 增益需加约 `+44.64 dB` 的通道校准，实际值以上板标定为准。

## 5. 网表默认值

默认 DUT 跳线 `H1–H4=2`、`HC1–HC3=2`，DDS `0.2 Vpp`、1 kHz 时，ngspice 结果：

| 状态 | DUT 输入 Vpp | DUT 输出 Vpp | ADC1 Vpp | ADC2 Vpp |
| --- | --- | --- | --- | --- |
| FE 旁路、BE 空载 | 5.127 mV | 804.7 mV | 218.7 mV | 201.2 mV |
| FE 串 10k、BE 空载 | 0.877 mV | 137.7 mV | 37.4 mV | 34.4 mV |
| FE 旁路、BE 接 1k | 5.124 mV | 210.8 mV | 218.6 mV | 52.7 mV |

由此得到默认配置的对照值：

- `Rin ≈ 2.06 kΩ`
- `Rout ≈ 2.82 kΩ`
- DUT 增益 ≈ `43.9 dB`
- CH1 通道增益 ≈ `42.67`
- CH2 通道增益 ≈ `0.25`
- 通道校准 ≈ `+44.64 dB`

这些值用于 L5 实测对照，不是实际板卡的最终标定值。
