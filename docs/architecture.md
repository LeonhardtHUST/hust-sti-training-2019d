# 架构说明

本文件描述**模块边界与依赖方向**，不记录引脚定义或算法细节。截至 2026-12-13：
`acquisition`（TIM6 → ADC1 → DMA1）、`signal_analysis`（直流偏置、峰峰值、相位）、
`key`（短按/长按去抖）、`uart_stream`（USB CDC，含扫频 CSV）、`ui`（1.8 寸
128x160 TFT，横屏 160x128，含扫频页）均已实现并接入主循环。
软件五的 `dds`（AD9959 寄存器编码）、`dds_board`（PD0–PD4 位翻转，已启用）、
`sweep_math`（对数频点/增益/截止频率/电阻公式）、`bode_fit`（TFT 用固定邻域
局部二次稳健拟合）、`board_control`（FE/BE PhotoMOS）、`measurement`（非阻塞扫频 + RIN/ROUT 两步测量）
和 `fault_diag`（故障范式特征/模板评分）也已实现；实际幅度、通道增益、
PhotoMOS 吸合电流与故障模板阈值仍需上板标定。
接口仍可调整，动已完成模块前先核对它的调用方。

## 模块边界

```text
acquisition
  TIM / ADC / DMA 采集接口：启动一次采集、查询完成、交回采样帧

signal_analysis
  直流偏置 / 幅度 / 相位相关算法：输入一帧采样数据，输出纯数值结果

uart_stream
  采样数据输出：把整帧数据交给上位机（VOFA+ 等），不参与计算

ui
  LCD 呈现：初始化屏幕、显示数值/状态/Bode 页，不参与业务计算；
  幅频拟合由纯 C 的 bode_fit 提供，ui 只负责把结果画成淡色曲线；
  文字经 ui_text 做 1-bit/灰度抗锯齿；原始折线硬边绘制，仅拟合曲线走 Wu 抗锯齿

ui_text
  RGB565 画布上的 UTF-8 字形查找与 4-bit 子像素 alpha 混合；
  不依赖 HAL，可在主机上把 ui_font_pack 渲染成 PPM 做 L2 预览

key
  用户输入：扫描、去抖、产出事件，不直接调用业务模块

dds
  Software V 的 AD9959 寄存器接口：只负责写频率/相位/幅度，不含测量策略；
  串行时序由注入的 dds_bus_t 提供，本身不依赖 HAL

dds_board
  AD9959 的 HAL 板级绑定：PD0–PD4 位翻转串行口、RESET、IO_UPDATE 与时钟参数；
  platformio.ini 的 -DXPULSE_DDS_ENABLED 控制是否编译

board_control
  三板测量链的 FE/BE PhotoMOS：PD5 切换前端 10 kΩ，PD6 切换后端 1 kΩ；
  只暴露“串联/负载是否接入”的板级语义，不暴露 HAL 类型

sample_plan
  按 DDS 设定频率计算 TIM6 周期，保留双通道转换时间并避开单音采样退化点

tone_fit
  输入双通道采样码、DDS 调谐频率和采样率，拟合基波幅值及有符号相位差

sweep_math
  Software V 的纯计算：对数频点、增益 dB、-3 dB 截止频率、输入/输出电阻；
  不依赖 HAL，可在主机上做 L2

bode_fit
  Software V 的纯计算：固定邻域局部二次回归 + bisquare 稳健重加权；
  不用动态内存，不依赖 HAL，可在主机上做 L2

fault_diag
  2019D 故障范式诊断：从 Rin/Rout 与扫频曲线提取中频增益、低频滚降、
  高频跌落和截止频率，按 6 维模板评分；R2 开路/R4 短路合并为 R2O_R4S，
  C1 翻倍标记为不可观测。纯计算、无 HAL、无动态内存，与上位机 TS 共用规则

measurement
  Software V 的测量编排：按状态机串起 dds → sample_plan → acquisition → tone_fit →
  board_control，支持 SWEEP / RIN / ROUT，并用 sweep_math 生成频点与派生量

host_link
  USB CDC 上位机控制通道：ISR 只把字节放进环形缓冲，主循环解析
  C/S/R/O/A/?/V/W/D/T 并通过 uart_stream 发送
  @OK/@ERR/@STATUS/@CLICK/@VERSION
```

## 依赖方向

```text
main ──► key, acquisition, signal_analysis, ui, uart_stream, measurement, dds_board,
         board_control, host_link, fault_diag
measurement ──► dds, acquisition, sample_plan, tone_fit, sweep_math, board_control
dds_board ──► dds, xpulse.h（HAL 只出现在这一层）
board_control ──► xpulse.h（HAL 只出现在这一层）
host_link ──► uart_stream（只发控制应答）
ui ──► signal_analysis, bode_fit, measurement（仅依赖结果结构体）、ui_text
uart_stream ──► measurement（仅依赖结果结构体，用于 CSV）
signal_analysis ──► acquisition（仅依赖采样帧视图）
sweep_math ──► 无
bode_fit ──► 无
fault_diag ──► sweep_math
ui_text ──► ui_font_pack（生成的字库表）

PC 浏览器（Web Serial） ──► USB CDC ──► host_link / uart_stream
```

规则：

- 依赖单向，不出现回指。`acquisition` 不认识 `ui` / `uart_stream`。
- `signal_analysis` 是纯计算模块：不得包含任何 `HAL_*` 调用、不得访问外设寄存器，
  便于在 PC 上用录制的数据离线验证算法。
- `uart_stream` / `ui` 只消费数据，不改数据。
- `dds` 不懂"扫频"，`measurement` 不懂"寄存器"，两者边界不得交叉。

## 数据所有权

- 采样缓冲区**由 `acquisition` 独占持有**。其它模块通过 `acq_frame_t` 拿到只读视图
  （`const uint16_t *`），不得写入。
- 视图有效期：从 `acq_get_frame()` 成功返回，到下一次 `acq_get_frame()` 为止。当前实现
  在取帧时把 DMA 缓冲区拆成两个通道数组，所以取帧后仍可读，但再取一帧就会被覆盖。
  调用方若需长期保留数据，必须自行拷贝。
- `signal_analysis` 的输出结构由调用方分配，模块内部不保留状态。
- `measurement` 的结果数组由模块自己持有，对外只提供 `const` 指针 + 长度。

## 并发约定

- 目前**无 RTOS**，全部逻辑跑在主循环。中断服务程序只做两件事：清标志、置标志。
- USB 接收中断只调用 `host_link_feed()` 拷贝字节到环形缓冲，不在 ISR 里解析命令或应答。
- 禁止在 ISR 中调用 `ui` / `uart_stream` / `dds`。
- `measurement_poll()` 与 `key` 轮询在主循环内串行执行，天然互斥，不需要锁。

## 初始化与主循环形态

```text
HAL_Init → SystemClock_Config → GPIO（CubeMX 生成）
        → acq_init → uart_stream_init → ui_init → key_init
        → measurement_init → dds_board_init → board_control_init → host_link_init
主循环：
        轮询 key 事件（短按单次采集 / 长按启动或中止扫频）
        → measurement_poll()（Software V，SWEEP/RIN/ROUT）
        → host_link_poll()（PC 命令 C/S/R/O/A/?/V/W/D/T）
        → 扫频进度/结果 UI 刷新
        → 板载红灯（PC2）500 ms 心跳
```

## PC 上位机边界

```text
host/src/core
  纯 TypeScript：拼行、FireWater 拼帧、扫频 CSV、命令编解码、波形/扫频分析；
  不依赖 Node、DOM 或 Web Serial，Node 测试和浏览器共用同一份实现

host/src/server.ts
  Node native TypeScript 本地静态服务器：托管 host/web，按请求把 .ts 去类型后
  作为 ES Module 返回；不接触串口、不保存数据

host/web
  浏览器 UI：Web Serial 直接打开 USB CDC，调用 core 解析/分析，uPlot 绘图，
  Blob 导出；Windows 优先 Chrome/Edge
```

## 尚未确定（`TBD`）

- 采样缓冲区是单缓冲 + 忙标志，还是双缓冲乒乓（当前是单缓冲，取帧时才拆通道）。
- UART 输出采用阻塞发送、中断发送还是 DMA 发送（当前是 USB CDC 分块发送）。
- AD9959 实际输出幅度、CH1/CH2 通道增益与 PhotoMOS 吸合电流的标定；
  引脚已确认，接线见 [AD9959 与三板测量接线](HARDWARE-WIRING.md)。

系统时钟不再是待定项：HSE 8 MHz + PLL → 170 MHz，以 `.ioc` 的 RCC 为准。

以上选择都不影响模块边界，实现时再定。
