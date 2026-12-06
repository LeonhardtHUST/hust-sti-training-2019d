# 软件五 —— 基于 AD9959 的简易电路特性测试

> 状态：**代码路径已实现，AD9959 板级绑定已启用，实机验收待硬件**（2026-12-06）。
> `dds` 已实现寄存器级编码（总线抽象、FR1/PLL、CSR 通道、FTW、CPOW、ACR/ASF、
> IO_UPDATE）；`dds_board` 已按 PD0–PD4 位翻转启用，25 MHz 参考 / PLL ×20 /
> 500 MSPS；`measurement` 已实现非阻塞扫频、对数频点、增益与 -3 dB 截止频率，
> 以及输入/输出电阻两步测量；`board_control` 控制 PD5/PD6 的 FE/BE PhotoMOS。
> PC 端浏览器上位机通过 Web Serial 接收波形/扫频 CSV、绘制 Bode、显示电阻并发送
> `C/S/R/O/A/?/V` 与 `W/D/T/F` 控制命令；协议见 [上位机 USB CDC 协议](HOST-PROTOCOL.md)，
> 接线见 [AD9959 与三板测量接线](HARDWARE-WIRING.md)。
>
> 仍未完成的是**实板标定与验收**：DDS 实际幅度、CH1/CH2 通道增益、PhotoMOS
> 吸合电流、DUT 跳线和 2019D 整机指标。完整硬件缺项见
> [硬件实测缺项](HARDWARE-TESTS.md)。

## 1. 对软件四的依赖

软件五不是独立工程，而是在软件四骨架上继续叠加：

| 软件四提供 | 软件五如何使用 |
| --- | --- |
| `acquisition`：TIM 触发的双通道 DMA 采集 | 原样复用。DDS 输出接被测电路输入，ADC 两通道分别测电路输入/输出 |
| `signal_analysis`：直流偏置、幅度、相位算法 | 原样复用。扫频只需要其中的**幅度**，相位可选记录 |
| `uart_stream`：整帧采样数据输出 | 复用做调试波形；扫频结果另行输出（格式 `TBD`） |
| `ui`：LCD 数值显示 | 扩展一个"扫频结果 / 幅频曲线"显示页 |
| `key`：按键事件 | 扩展第二个事件（单次测量 / 启动扫频） |

结论：**软件五的增量只应落在 `dds` 与 `measurement` 两个模块**，加上 `ui`、`key`、`uart_stream`
里少量扩展点。若发现需要改动 `acquisition` 的接口，说明软件四的接口设计有问题，应先回头修接口。

## 2. 复用边界

- `signal_analysis` 的输入仍然是"一帧两通道采样数据"，软件五**不引入新的采样通路**。
- 扫频过程中的每一次频点测量 = 一次软件四式的采集 + 一次幅度提取。
- 因此软件五不复制采集代码，只做循环编排（见第 4 节状态机）。

## 3. AD9959 DDS 集成边界

`dds` 模块**只负责"把频率/相位/幅度写进芯片"**，不含任何测量策略：

| 属于 `dds` | 不属于 `dds` |
| --- | --- |
| SPI（或并口）底层收发时序 | 扫频点如何选取 |
| 寄存器/通道地址映射、写保护解锁 | 何时切换频点 |
| 频率调谐字（FTW）换算 | 幅度如何换算成被测电路增益 |
| 通道选择与使能 | 稳定等待时间策略 |
| 幅度/相位标度写入 | 结果存储与曲线拟合 |

接口形态（见 `Core/Inc/dds.h`）：

- `dds_init(const dds_bus_t *bus, const dds_config_t *config)`：复位、写 FR1/PLL、
  使能通道、幅度置满量程；`dds_bus_t` 由板级层注入，`dds.c` 不直接依赖 HAL。
- `dds_set_frequency()`：`FTW = round(f × 2^32 / f_sysclk)`，写 CFTW0 后发 IO_UPDATE。
- `dds_set_amplitude()`：10 位 ASF，写 ACR 并启用 amplitude multiplier。
- `dds_set_phase()`：14 位 POW，写 CPOW0。
- `dds_set_channel_mask()` / `dds_is_ready()` / `dds_sysclk_hz()`。

板级绑定在 `app/src/dds_board.c`，已按确认接线启用：PD0 = SDIO0、PD1 = SCLK、
PD2 = CS、PD3 = I/O_UPDATE、PD4 = RESET；模块板载 25 MHz 晶振，PLL ×20 →
500 MSPS；CH0 SMA 接三板前端 RF1。P0–P3、PDC、SDIO1–3 在模块 P2 上接 GND。
PD5/PD6 由 `board_control` 控制 FE/BE PhotoMOS。详细接线见
[AD9959 与三板测量接线](HARDWARE-WIRING.md)。

## 4. 测量状态机概念

`measurement` 是软件五唯一的编排者，主循环只需周期调用 `measurement_poll()`：

```text
IDLE ──(按键/命令)──► SET_FREQ ──► SETTLE ──► ACQUIRE ──► ANALYZE ──► STORE
                          ▲                                              │
                          │                                              ▼
                          └────────── NEXT_POINT ◄──(还有频点)──── 判断
                                                                        │
                                                              (频点用尽) ▼
                                                                     REPORT ──► IDLE
```

- `SET_FREQ`：调 `dds_set_frequency()`，无阻塞返回。
- `SETTLE`：等待 `MEASUREMENT_SETTLE_MS`（默认 10 ms），到时调 `acq_start()`。
- `ACQUIRE`：轮询 `acq_is_done()`，**不阻塞等待**；超时进入 `ERROR`。
- `ANALYZE` / `STORE`：当前实现合并在取帧后的同一步：`sa_channels_analyse()` 取
  CH1=输入、CH2=输出，算增益后写入结果数组。
- `REPORT`：全部频点完成后计算中频增益与 -3 dB 截止频率，等待主循环显示/上传，
  再调 `measurement_ack()` 回到 `IDLE`。
- 任意状态可被 `measurement_abort()` 打断回到 `IDLE`；错误统一进 `ERROR` 并保留已完成
  的数据点。LCD 错误页显示 DDS / ACQ / TIMEOUT / SIGNAL / RANGE 对应的原因与
  排查提示，`@STATUS` 同时上报 `err=<code>`。

`RIN` / `ROUT` 复用同一状态机，但只做两次采集：

```text
RIN: FE 旁路 + BE 空载 -> 测 Vin_open
     FE 串 10k + BE 空载 -> 测 Vin_loaded -> 算 Rin -> REPORT
ROUT: FE 旁路 + BE 空载 -> 测 Vout_open
      FE 旁路 + BE 1k  -> 测 Vout_loaded -> 算 Rout -> REPORT
```

- 扫频点按 `MEASUREMENT_CH1_ADC_GAIN` / `MEASUREMENT_CH2_ADC_GAIN` 换算回 DUT 端电压。
- 电阻测量用原始 ADC Vpp 比值，通道增益抵消。
- 默认 DUT 跳线 `H1–H4=2`、`HC1–HC3=2` 时，网表预期 `Rin≈2.06 kΩ`、`Rout≈2.82 kΩ`。

状态机全部在主循环里跑，中断里只置标志位，避免在 ISR 中调用 DDS / UART。
单次采集、扫频和电阻测量共用 KEY1：短按单次采集，长按 1 s 启动/中止扫频
（Bode 页内长按改为切换曲线高亮）；上位机可用 `R` / `O` 启动电阻测量。

扫频参数不再只能改宏：上位机 `W <fmin> <fmax> <points> <settle_ms>` 可在
100 Hz–100 kHz、2–128 点、1–200 ms 稳定等待内下发，固件再用
`points × (settle_ms + 25 ms) ≤ 20000 ms` 限制总时长。配置只保存在 RAM，
断电恢复 `MEASUREMENT_F_MIN_HZ` / `MEASUREMENT_F_MAX_HZ` / 61 点 / 10 ms。
上位机提供快速 / 标准 / 精细 / 音频段 / 高频段五个挡位和自定义输入；
LCD 进度页与结果页的 FMIN/FMAX、每十倍频程点数按**本次运行**的配置显示。

TFT 文本统一使用 6×12 字模（26 字符 × 10 行），比 8×16 小半档，可多显示两行；
扫频进度页增加当前点增益/相位、FMIN/FMAX 与每十倍频程点数，结果页增加
CH2/CH1 增益和 Vpp/DC 差值。

扫频成功后，1.8 寸 TFT 自动进入 Bode 页：对数频率轴、自动 dB 量程、绿色原始
折线和淡蓝色拟合曲线，底部显示中频增益、-3 dB 截止频率和点数。Bode 页内：

- **短按**移动红色光标到下一个频点，读数行显示 `F=... G=... FIT=...`；
- **双击**（两次短按间隔 ≤ 当前双击窗口，默认 450 ms）退出 Bode 页，
  回到扫频摘要页；窗口可由上位机 `D <ms>` 在 150–750 ms 内调整；
- **长按**切换高亮曲线：默认原始测量折线用亮绿 2 px、拟合曲线用暗蓝灰 1 px；
  切换后拟合曲线高亮、原始折线变暗，再长按切回；
- 退出到摘要页后，**长按**启动一次新扫频。

双击窗口与交互测试由 `key_set_double_click_ms()` / `key_double_click_ms()`
在运行期维护，`KEY_LONG_PRESS_MS` 仍固定 1000 ms，窗口上限 750 ms 保证不会
把短按吞成长按。上位机 `T 1` 进入测试模式后，KEY1 短按只测间隔：TFT 显示
`THRESHOLD / LAST CLICK / RESULT / CLICKS`，同时每按一次发一条
`@CLICK ms=...,thr=...,ok=...,n=...,first=...` 给上位机，两边实时同步；
长按或 `T 0` 退出测试。上位机还提供鼠标双击测试区，可在同一挡位下对照手感。

标题行显示当前高亮对象（`HL=RAW` / `HL=FIT`），底部提示行为
`1:NEXT 2:EXIT HOLD:HILITE`。

拟合算法分两套：TFT 用 `app/src/bode_fit.c` 的固定 9 点局部二次回归 + bisquare
稳健重加权，无动态内存、约 1 万次浮点乘加；浏览器上位机用
`host/src/core/analysis/bode-fit.ts` 的自适应带宽 LOESS，带 LOO-CV 选带宽和
bisquare 稳健迭代，适合 x64 工作站。

### 4.1 故障范式诊断

2019D 发挥部分要求判断 R1–R4 开路/短路、C1–C3 开路以及 C2/C3 容量翻倍。
本工程把“故障”看成**端口动态特征的模式**，而不是单个阈值：

- 特征：1 kHz `Rin` / `Rout`、中频增益、`mid − gain(100 Hz)` 低频滚降、
  `gain(3 kHz) − gain(50 kHz)` 高频跌落、低/高端 −3 dB 频率；
- 模板：每个故障一条 6 维区间，按 `log10` 电阻距离和归一化频响距离评分；
- 歧义：R2 开路与 R4 短路在现有端口上同构，返回 `R2O_R4S`；
  C1 翻倍在 100 Hz 以上不可观测，正常结果带提示位；
- 基线：第一次正常诊断把特征存 RAM，用于 C3 开路/C2 翻倍的相对判断。

固件 `F` 命令自动执行 RIN → ROUT → 31 点/5 ms 快扫（约 1.0 s），
然后把 `@FAULT code=...,conf=...,alt=...,...` 发给上位机，并在 TFT 上显示
故障页（故障码、置信度、次优、Rin/Rout、中频/低滚降/高跌落）。诊断期间
其他测量命令返回 `@ERR BUSY`，长按 KEY1 或 `A` 中止并恢复原扫频配置。
上位机同时用 `host/src/core/fault-diag.ts` 对收到的扫频 + R/O 结果做一次
独立复核，和板载结果并列显示。

理论推导、ngspice 标称值、模板区间和不可观测性分析见
[被测放大器分析](DUT-ANALYSIS.md)。**C1 翻倍、C3 开路的 1.2 dB 差异属于
弱特征，必须实板确认重复性后再定最终阈值。**

## 5. 对数扫频概念

线性扫频在宽频带内低频点过稀、高频点过密，因此采用**对数（等比）频率轴**：

```text
f_k = f_min × (f_max / f_min)^(k / (K − 1)),  k = 0 … K−1
```

- 每十倍频程点数 `P`（`TBD`，例如 20）：
  `K = floor(P × log10(f_max / f_min)) + 1`
- 相邻点比值：`f_{k+1} / f_k = (f_max / f_min)^(1/(K−1))`，恒定。
- 绘制时横轴取 `log10(f)`，曲线才是标准幅频特性形状。
- `f_min` / `f_max` / `P` 均 `TBD`，取决于被测电路与题目指标。

实现注意：`powf()` / `log10f()` 来自 `<math.h>`，会引入浮点库，需要确认链接与栈开销（`TBD`）。
若不希望引入浮点库，可用查表或定点迭代，属于实现选择。

## 6. 幅频响应工作流

```text
设置频点 f_k ──► DDS 输出正弦 ──► 被测电路 ──► ADC 采集 (输入 CH?, 输出 CH?)
                                                    │
                                                    ▼
                                        Vpp_in(f_k), Vpp_out(f_k)
                                                    │
                                                    ▼
                          gain_dB(k) = 20 × log10( Vpp_out / Vpp_in )
                                                    │
                                                    ▼
                                    存入 measurement_point_t 数组
                                                    │
                              (全部频点完成) ──► 输出 / 显示 / 上位机绘图
                                                    │
                                                    ▼
                         由曲线求上限截止频率 fH（−3 dB 点）等派生量
```

- 幅度取**峰峰值**而非单点采样，抗噪更好，复用 `signal_analysis` 的 Vpp。
- 相位可顺带记录，但增益与截止频率只依赖幅度。
- `−3 dB` 点求解：在幅频数据上查找 `gain_dB` 首次低于 `gain_mid − 3 dB` 的区间，再线性/对数插值。
  具体判据（以中频增益为基准还是以 0 dB 为基准）`TBD`。

## 7. 实施清单

`dds`：

- [x] 确认 AD9959 供电、参考时钟与 PD0–PD4 位翻转引脚（P3 排针，已启用）
- [x] 实现寄存器写时序（含 `IO_UPDATE` 脉冲）
- [x] 实现 FTW 换算：`FTW = round(f_out × 2^32 / f_sysclk)`
- [x] 实现通道使能与幅度标度（ASF）
- [ ] 上电自检：回读或写-读校验（`TBD`，当前只写不读）

`measurement`：

- [x] 结果数组与容量检查
- [x] 对数频点生成
- [x] 状态机迁移与超时保护（单频点采集超时 → `ERROR`）
- [x] 与 `key` 的事件对接（短按单次采集 / 长按启动或中止扫频）
- [x] RIN/ROUT 两步采集状态机（旁路/串联、空载/带载）
- [x] CH1/CH2 通道增益校准宏（网表默认 42.67 / 0.25，可 `-D` 覆盖）

集成与呈现：

- [ ] 被测电路输入/输出到 ADC 通道的映射与前端调理（`TBD`，硬件）
- [ ] 增益标定（含前端衰减系数，硬件）
- [x] LCD 显示扫频进度与结果，CSV 经 USB CDC 上传
- [x] 扫频成功后 LCD 显示 Bode 页（对数频率轴、自动 dB 量程、原始折线 + 淡色拟合线）
- [x] Bode 页按键交互：短按移动频点光标、双击退出、长按切换原始/拟合曲线高亮
- [x] 运行期扫频参数 `W`（100 Hz–100 kHz、2–128 点、1–200 ms），LCD/Bode 按本次配置显示
- [x] 运行期双击窗口 `D`（150–750 ms）与 KEY1 交互测试 `T`，TFT/上位机同步 `@CLICK`
- [x] PC 浏览器上位机：Web Serial 接收波形/扫频，绘制 Bode 与稳健拟合曲线，导出 CSV，发送 `C/S/R/O/A/?/V`、`W/D/T` 与 `F`
- [x] 截止频率等派生量计算
- [x] 输入/输出电阻计算与 `@STATUS` 上报
- [x] 输入/输出电阻的串联/负载电阻切换控制脚（PD5/PD6，board_control）
- [x] 故障范式诊断 `F`：RIN → ROUT → 31 点快扫 → `fault_diag` 模板评分 → `@FAULT` + TFT 故障页
- [x] 上位机故障面板：板载 `@FAULT`、本机复核、正常基线、`R2O_R4S` 合并与 C1 翻倍提示
- [ ] 故障模板按实板 β/Vcc/通道增益重新标定（L5，硬件）

## 8. 三类工作的分界

### 8.1 作业要求（必须实现）

- AD9959 输出可控频率的正弦信号，驱动被测电路。
- 按键触发一次自动化测量流程。
- 完成 2019D「简易电路特性测试仪」要求的测量项目与显示（具体指标以题目原文为准，
  常见项包括：输入电阻、输出电阻、增益、幅频特性曲线与上限截止频率）。
- 幅频特性采用对数频率轴扫频获得。
- 结果在 LCD 上显示（或按题目要求的方式呈现）。

当前代码已覆盖：DDS 激励写入、按键/上位机触发、双通道采集、对数扫频、增益/截止频率、
输入/输出电阻两步测量、LCD 进度/摘要/Bode 页与拟合曲线、CSV 上传。实际 DDS 幅度、
通道增益和 PhotoMOS 吸合电流仍需上板标定。

### 8.2 课程 / 参考设计思路（非强制，可替换）

- 用状态机而非阻塞延时串起"设频 → 稳定 → 采集 → 计算"。
- 复用软件四的双通道同步采集，一次采集同时拿到输入与输出幅度。
- 用峰峰值作为幅度度量，用积化和差/正交法顺带取相位。
- 扫频在中频段加密、在两端稀疏（非均匀对数分布）。
- `−3 dB` 点用相邻两点插值而非取最近点。

### 8.3 可选扩展（有余力再做）

- [已实现] 扫频结果通过 USB CDC 上传，浏览器上位机绘 Bode 图并导出 CSV。
- 自动化故障判定（元件开路/短路识别），按题目要求输出结论。
- 多次采集取平均以抑制噪声，或对 Vpp 做滑动中值滤波。
- 校准表：对 DDS 输出幅度随频率的跌落做补偿。
- 扫频过程可视化进度条。

> 以上扩展均不在本次初始化范围内。
