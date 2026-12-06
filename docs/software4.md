# 软件四 —— 双通道正弦信号参数测量

> 状态：**主线功能已打通，屏幕已换 1.8 寸，待标定与实板验收**（2026-12-06）。采样链路
> （TIM6 → ADC1 双通道 → DMA1）、分析、按键、LCD 显示、USB CDC 输出均已实现；
> 2026-11-17 用 2.0 寸 320×240 屏在板上跑通过标题与静态界面。2026-12-06 改用
> 1.8 寸 128×160 TFT（横屏 160×128，默认 ST7735S），新屏的方向、颜色、边界和
> 文字版式尚未上板确认。
> 2026-12-05 补了非阻塞心跳、ADC 错误恢复和可标定的 VREF/前端系数宏；
> 尚未验证的仍是 L5 项：数值读数精度（`VREF+` 未标定）、VOFA+ 波形、相位实测误差。
> 输入悬空时 Vpp 会读到 80–800 mV 的噪声，属高阻节点拾噪，不是零点漂移。
> PC 端浏览器上位机已能通过 Web Serial 接收 FireWater 波形、重算 Vpp/DC/相位并导出 CSV；
> 协议见 [上位机 USB CDC 协议](HOST-PROTOCOL.md)。
> 完整硬件缺项见 [硬件实测缺项](HARDWARE-TESTS.md)。

## 1. 作业要求

对两路 1 kHz 正弦输入信号做一次性的同步采集与参数测量：

1. 由 TIM 定时触发、单个 ADC 以规则组（regular group）方式轮询两个通道进行采样。
2. 每个通道每个信号周期采样 400 点，一次采集覆盖 2 个周期。
3. 采样数据由 DMA 搬运到内存缓冲区，不使用逐点中断读取。
4. 按键触发一次完整采集。
5. 通过 UART 把完整采样数据发出，供 VOFA+ 等上位机绘图。
6. 在 LCD 上显示：
   - CH1 / CH2 峰峰值电压（Vpp）
   - CH1 / CH2 直流偏置（DC offset）
   - 两路信号相位差（单位：度）
7. 相位差必须使用课程要求的**积化和差 / 正交分解**方法计算，而不是简单的过零比较。

## 2. 派生采样参数

信号频率 `f = 1 kHz`，每周期每通道 `N = 400` 点，故序列触发率为 `f × N`。

| 项目 | 符号 | 目标值 | 说明 |
| --- | --- | --- | --- |
| 输入信号频率 | `f` | 1 kHz | 两路同频正弦 |
| 每通道每周期采样点数 | `N` | 400 点 | 每 2.5 µs 一个点 |
| 序列触发率 | `fs = f × N` | 400 kHz | TIM 更新事件触发 ADC |
| 触发间隔 | `Ts = 1/fs` | 2.5 µs | 也是同一通道相邻采样点的间隔 |
| 采集周期数 | `M` | 2 个周期 | — |
| 每通道采样点数 | `N × M` | 800 点 | 单次采集 |
| 通道数 | — | 2 | CH1 / CH2 |
| ADC 转换结果总数 | `N × M × 2` | 1600 | 缓冲区总容量（按 `uint16_t` 计 3200 B） |
| 单次采集时间窗口 | `M / f` | 2 ms | 800 × 2.5 µs |
| 触发定时器计数周期 | `Ts` | 2.5 µs | 已定为 TIM6：PSC = 4 / ARR = 84，见下 |

### 2.1 实现时必须核对的时序预算

单 ADC、双通道、规则组扫描，一次触发内要依次完成 2 次转换，因此：

- 若**一次触发转换 2 个通道**：相邻两次触发间隔 2.5 µs，单次转换预算仅 **1.25 µs**
  （含采样时间 + 12 位转换时间），ADC 时钟与采样时间需据此选型。
- 若改为**两通道交替触发**：序列触发率需提高到 800 kHz，才能保证每通道 400 kHz。

本仓按**一次触发转换 2 个通道**实现：TIM6 以 400 kHz 触发 ADC1 依次转换 CH1 → CH2，
ADC 时钟 42.5 MHz（SYSCLK/4）、采样时间 6.5 周期，两通道合计约 894 ns，小于 2.5 µs 的
触发间隔。

### 2.2 电压换算

12 位 ADC，码值 `code ∈ [0, 4095]`：

```text
V = code / 4095 × VREF+
```

`VREF+` 与前端衰减/偏置电路的换算系数：`TBD`（依赖实际硬件与标定）。

## 3. 预期数据流

```text
KEY 按下
   │
   ▼
acquisition: 启动一次采集（重置 DMA 计数、使能 TIM 触发）
   │
   ▼
TIM 更新事件 (400 kHz) ──► ADC 规则组 (CH1, CH2) ──► DMA ──► 采样缓冲区
   │
   ▼
DMA 传输完成 (1600 个结果) ──► 采集完成标志
   │
   ├──► signal_analysis: DC offset / Vpp / 相位差（积化和差 + 正交）
   │          │
   │          └──► ui: LCD 显示六项数值
   │
   └──► uart_stream: 完整 1600 点数据帧 ──► VOFA+ 上位机
```

约束：UART 输出与 LCD 刷新都在主循环内完成，不得阻塞下一次采集触发；
采集缓冲区在数据被分析、发送完毕前不能被新的采集覆盖（双缓冲或"忙"标志，`TBD`）。

## 4. 规划模块

| 模块 | 文件 | 职责 | 依赖 |
| --- | --- | --- | --- |
| `acquisition` | `Core/Inc/acquisition.h`、`Core/Src/acquisition.c` | TIM / ADC / DMA 采集接口，持有采样缓冲区的所有权 | 无（内部使用 HAL） |
| `signal_analysis` | `Core/Inc/signal_analysis.h`、`Core/Src/signal_analysis.c` | 直流偏置、峰峰值、相位差算法，纯计算 | 只依赖 `acquisition` 的数据视图 |
| `uart_stream` | `Core/Inc/uart_stream.h`、`Core/Src/uart_stream.c` | 把整帧采样数据按上位机可解析的格式输出 | `acquisition` 的数据视图 |
| `ui` | `Core/Inc/ui.h`、`Core/Src/ui.c` | LCD 初始化与数值显示 | `signal_analysis` 的结果结构 |
| `key` | `Core/Inc/key.h`、`Core/Src/key.c` | 按键扫描、去抖、事件上报 | 无 |

`main.c` 只做三件事：调用各模块 `*_init()`、轮询按键事件、把结果分发给 `ui` / `uart_stream`。

## 5. 实施清单

外设与时钟（CubeMX）：

- [x] 选择系统时钟方案：HSE 8 MHz + PLL → 170 MHz
- [x] 配置 TIM 触发源：TIM6，PSC = 4 / ARR = 84，更新事件作 TRGO → 400 kHz
- [x] 配置 ADC：ADC1，12 位，SYSCLK/4，采样 6.5 周期，规则组 CH1 → CH2，触发源 T6_TRGO
- [x] 配置 DMA：DMA1_Channel1，ADC1 请求，半字宽度，NORMAL 模式，传输 1600 个半字
- [x] 配置 UART 输出通道：改用板载 USB-C 的 CDC 虚拟串口（PA11/PA12，48 MHz 由
      HSI48 + CRS 提供），不占用额外 USB-TTL
- [x] 配置 LCD：SPI2 单向主机（PB13 SCK / PB15 MOSI，SPI mode 0，
      5.3125 MBits/s，适配 2.54 飞线），
      PA5=RST、PA6=BLK、PA7=CS、PB14=DC，1.8 寸 128×160 TFT（横屏 160×128，
      默认 ST7735S；若模组为 ST7789 用 `-DLCD_1_80_CONTROLLER=7789`，
      颜色反相/红蓝互换用 `-DLCD_1_80_INVERT=1` / `-DLCD_1_80_BGR=1`）。
      2.54 飞线用 P2 排针，逐脚接线见 [LCD 2.54 飞线接线](LCD-WIRING.md)
- [x] 配置 KEY 输入引脚与上下拉：PB8（BOOT0），内部下拉，按下为高

软件：

- [x] `acquisition`：缓冲区、`acq_start()` 启动链路、DMA 完成回调置位、`acq_get_frame()` 拆通道交回视图
- [x] `signal_analysis`：电压换算（`VREF+` 待标定）、去直流、峰峰值、正交法相位差；相位差取 `atan2` 绝对值，输出 `0°–180°` 大小，不区分超前滞后
- [x] `uart_stream`：VOFA+ FireWater 文本，每点一行 `ch1,ch2`，800 行覆盖两通道各 800 点；512 B 分块 + 超时，不阻塞采集
- [x] `ui`：1.8 寸 128×160 TFT 驱动适配（默认 ST7735S），使用 6×12 字模
      （26 字符 × 10 行），显示 Vpp、DC、相位、CH2/CH1 增益和电压/直流差值；
      V 转 mV 只在显示层做
- [x] `key`：10 ms 扫描、连续 3 次一致才翻转、按下沿上报一次，已接入主循环
- [x] `main.c`：初始化与主循环编排（取帧 → 分析 → 显示 → 串口）；红灯心跳改为
      主循环 `HAL_GetTick()` 每 500 ms 翻转，TIM6 只作 ADC 触发源、不使能更新中断

### 5.1 主机回归（L2）

`signal_analysis` 不依赖 HAL，可以直接用主机 GCC 跑合成正弦对照，不需要开发板：

```bash
./tests/host/run.sh
```

脚本会编译并运行 `test_signal_analysis`、`test_dds`、`test_sweep_math` 和
`test_measurement_state`；也可以单独编译软件四这一项：

```bash
gcc -std=c11 -Wall -Wextra -Werror -I Core/Inc \
    tests/host/test_signal_analysis.c Core/Src/signal_analysis.c \
    Core/Src/signal_math.c -lm -o sa_test
./sa_test
```

覆盖验收信号（CH1 1–2.5 V、CH2 0–2 V、CH2 滞后 60°）的 Vpp / 直流偏置 / 相位差，
以及 0°、90°、180°、超前 60°、交换通道和非法输入。`tests/` 不在 `build_src_filter`
白名单里，不会进入固件。

## 6. 待确认的硬件 / 外设项

以下内容**本仓库刻意留空**，不做猜测：

| 项目 | 状态 | 备注 |
| --- | --- | --- |
| ADC 实例 | ADC1 | 已配置 |
| ADC 通道号 | IN1 / IN2（PA0 / PA1） | 单端输入，已配置 |
| TIM 实例 | TIM6 | 已配置，TRGO 触发 ADC |
| DMA 控制器与通道 | DMA1_Channel1，`DMA_REQUEST_ADC1` | 已配置，半字、NORMAL、1600 |
| UART / 串口 | USB CDC 虚拟串口（PA11/PA12） | 已配置；不经外部 USB-TTL |
| LCD 型号、总线（SPI/I2C/并口）、引脚 | 1.8 寸 128×160 TFT（横屏 160×128，默认 ST7735S），SPI2（PB13/PB15）+ PA5/PA6/PA7/PB14 | 已配置；控制器型号待模组丝印/实板确认 |
| KEY 引脚与有效电平 | PB8，内部下拉，高电平有效 | 已配置 |
| `VREF+` 与前端换算系数 | 待标定 | 代码通过 `SA_ADC_VREF_V` / `SA_FRONTEND_INPUT_SCALE` 覆盖，默认 3.0 V / 4096；若实测 VDDA 为 3.3 V，读数会偏低约 9% |
| 系统时钟 | HSE 8 MHz + PLL → 170 MHz | 已配置 |

## 7. 验收清单

> 以下全部属于 L5 实板/仪器验收；本轮代码工作只做到 L2/L3/L4，未勾选不代表代码未实现。

- [ ] 按键按下后 2 ms 内完成一次 1600 点采集，且可重复触发不丢帧
- [ ] VOFA+ 中两路波形为完整 2 个周期，每周期 400 点，波形无缺口、无错位
- [ ] Vpp 测量值与示波器读数偏差在允许范围内（`TBD` 指标）
- [ ] DC offset 测量值与万用表/示波器平均值一致
- [ ] 相位差读数为 `0°–180°` 内的大小，不出现负值；交换两路输入后读数不变（差值应在顺序采样偏移量级内）
- [ ] 相位差在额定频点上的误差满足课程要求（`TBD` 指标）
- [ ] 采集期间 LED 心跳不停顿（说明未阻塞主循环）
- [ ] 连续触发 100 次无死机、无缓冲区越界

### 7.1 实板进展

**2026-11-17 已确认**

- 已烧录（当时的 2.0 寸 320×240 屏）：LCD 初始化成功，横向比例正常，标题与状态行可读。
  换 1.8 寸屏后需要重新做一次 S4-10/S4-11。
- 已确认：`.ioc` 与板级 `F_CPU` 均为 170 MHz，构建前时钟检查通过。
- 已知现象：输入悬空时 Vpp 读到 80–800 mV 抖动，属高阻节点拾噪；接上低阻信号源后应消失。
- 已知偏差：换算系数仍为 3.0 V / 4096，若 VDDA 实为 3.3 V，所有 mV 读数偏低约 9%。

**2026-12-05 代码侧收尾**

- 心跳改为主循环节流，ADC 校准/转换错误可恢复，VREF 与前端系数可用构建宏覆盖。
- L2：`./tests/host/run.sh` 全部通过；L3：`pio run` SUCCESS；L4：CubeMX 重生成
  无 `Cannot map`，`MX_ADC1_Init` / `MX_TIM6_Init` / `MX_SPI2_Init` / `MX_USB_Device_Init`
  齐全，USER CODE 块保留。
- 仍待 L5：5 项读数、VOFA+ 波形、相位误差、连续触发、长按/短按、心跳不阻塞。
  逐项步骤见 [硬件实测缺项](HARDWARE-TESTS.md)。
