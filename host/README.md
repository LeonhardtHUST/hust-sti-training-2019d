# host/：浏览器上位机

PC 端上位机，使用 **Node.js native TypeScript + 浏览器 Web Serial**：

- Node 只做本地静态服务器，并把 `host/src/**/*.ts`、`host/web/**/*.ts` 按请求
  去类型后作为 ES Module 返回；不接触串口。
- 浏览器通过 Web Serial 直接打开板载 USB CDC（`0x0483:0x5740`），接收波形/扫频
  数据并发送 `C/S/R/O/A/?/V`、`W/D/T`、`K` 与 `F` 控制命令。
- 协议见 [docs/HOST-PROTOCOL.md](../docs/HOST-PROTOCOL.md)。

## 环境

- Node.js ≥ 22.13（`node:module.stripTypeScriptTypes` 从 22.13 起提供）
- pnpm / npm / Vite+ 任一
- Chrome / Edge 89+（Windows 优先）
- STM32 Virtual COM Port 驱动（Windows 设备管理器能看到 COM 口即可）

## 安装与启动

在仓库根目录：

```bash
pnpm --dir host install
pnpm --dir host start --open
```

或进入 `host/`：

```bash
pnpm install
pnpm start --open
```

默认地址 `http://127.0.0.1:8080/`。可用参数：

```text
--port <端口>   默认 8080；0 表示随机端口
--host <地址>   默认 127.0.0.1
--open          启动后用系统浏览器打开
--help, -h      帮助
```

Web Serial 要求安全上下文，`http://127.0.0.1` 和 `http://localhost` 满足要求。

## 使用

1. 浏览器打开 `http://127.0.0.1:8080/`。
2. 点击“连接”，在 Web Serial 弹窗中选择 `STM32 Virtual ComPort`（或 `0x0483:0x5740`）。
3. 可用按钮：
   - 单次采集 `C` 自动完成 1 kHz 波形、输入和输出电阻。按 `A` 可中止。仅采波形使用 DDS 单点面板。
   - 启动扫频 `S`
   - 输入电阻 `R`
   - 输出电阻 `O`
   - 中止 `A`
   - 查询状态 `?`
   - 查询版本 `V`
4. 波形页显示 CH1/CH2 时域曲线和 Vpp/DC/相位；扫频页显示 Bode 曲线、中频增益和
   −3 dB 上下限。中频取 1 kHz 增益，若没有该频点则按对数频率插值。
   频段未覆盖 1 kHz 时不推算中频或截止点。扫频相位为输出相对输入的有符号角度。
   Bode 原始折线下方会叠加一条淡色拟合曲线；上位机使用自适应
   带宽 LOESS（局部二次回归）＋留一交叉验证＋bisquare 稳健迭代，适合桌面浏览器。
5. 设备进入 `ERROR` 时，`@STATUS` 的 `err=SIGNAL/TIMEOUT/...` 会显示在命令状态区，
   并写入一次错误日志。
6. 没有硬件时可以打开“演示模式”。演示模式不是静态假数据，而是在协议层
   模拟一台工作正常的 2019D：按 `docs/HARDWARE-WIRING.md` 与
   `docs/DUT-ANALYSIS.md` 的正常态基线（Rin 2.06 kΩ、Rout 2.82 kΩ、
   1 kHz 约 43.5 dB、低频极点约 306 Hz、高频极点约 173 kHz）生成 1 kHz 双通道波形和
   2 Hz–1 MHz 对数扫频。`C/S/L/A/R/O/?/V/W/D/T/F`、双击测试、
   故障诊断、记录基线与导出/导入全部可用；命令仍走
   `CommandQueue → ProtocolRouter`，与真实串口是同一条代码路径。
7. “扫频与按键配置”面板：
   - **扫频参数**：快速 / 标准 / 精细 / 音频段 / 高频段五个预设，或直接改
     起始/终止频率、点数、稳定等待；下方给出预计耗时。点“下发扫频参数”发
     `W <fmin> <fmax> <points> <settle_ms>`。范围 2 Hz–1 MHz、2–128 点、
     5–200 ms。频点取整到 Hz 并严格递增。跨越 1 kHz 且至少三点时保留 1 kHz。
     每点计入稳定等待、25 ms 开销和两个信号周期，合计不超过 20 s；非法值在浏览器内拦下。
   - 修改预设或输入参数后，直接按 S 或 L 会先下发 W，设备确认后才开始扫频。
     截止频率卡片按本次 CSV 显示频段。若未测到上限且终点低于 250 kHz，可点
     “重扫 100 Hz–250 kHz”更新板上普通扫频配置并立即测量。若设备拒绝扩频，
     请核对板上固件。更新浏览器页面不会更新 STM32 固件。
   - **双击速度**：200/300/450/600/750 ms 五挡，点“下发双击窗口”发 `D <ms>`。
   - **交互测试**：点“进入板载测试”发 `T 1`，之后在板载 KEY1 上连续短按，
     TFT 测试页和页面下方的板载读数同步显示间隔 / 通过 / 太慢；长按 KEY1 或
     点“退出板载测试”发 `T 0` 退出。上方虚线框可用鼠标双击，按当前挡位在
     主机侧独立测量双击间隔，不需要硬件。
   - 扫频与双击配置只保存在设备 RAM，断电恢复默认值（101 点 / 10 ms / 450 ms）。
8. “DDS 单点测试”面板：
   - 输入频率（1–250 MHz）和 ASF（0–1023），点“保持输出”发
     `K <freq> <asf>`，点“K + 采波形”再发 `C` 采集 CH1/CH2。
   - `K` 只保持 CH0，不重写 `FR1/CSR`；模块应在 XPulse 之前上电，或先复位
     XPulse。CH0 没有接到 ADC，1 kHz、幅度和 80 MHz 分量仍需示波器人工确认；
     面板给出 1 MΩ、DC、20 MHz 带宽限制下的判据。
   - 1 kHz 约 0.1–0.2 Vpp 属正常：模块 C5 1 µF + R3 51 Ω 构成约 3.1 kHz 高通。
9. “故障诊断”面板：
   - 点“运行诊断”发 `F`，板子自动执行 RIN → ROUT → 31 点快扫（100 Hz–250 kHz，5 ms 稳定等待），
     随后返回 `@FAULT code=...,conf=...,alt=...,...`；面板显示故障码、置信度、
     次优候选、Rin/Rout 和频响特征，TFT 同时显示故障页。
   - 也可以先手动完成 R、O、S，再点“运行诊断”（未连接时直接用当前数据在本机
     诊断）。主机和固件使用同一套模板；面板底部给出“主机复核”结果。
   - “记录正常基线”保存当前正常态特征（仅本次页面会话），用于区分 C3 开路/
     C2 翻倍的弱变化。
   - 电阻故障用 Rin 和 1 kHz 增益复核，Rout 无效时显示为“—”。候选组
     `R1S_R2S` 可测基极电压区分，`R2O_R4S` 可测发射极电压区分。
     各状态的仿真参考值见[三板电阻故障判定矩阵](../docs/simulation/resistor-matrix.md)。
10. “导出 / 导入”面板：
   - “会话 ZIP · 排障报告”在本地生成 `report.md`、`diagnosis-prompt.md`、`session.json`，
     以及已有波形、扫频数据的 CSV 和 SVG。交给 agent 时请从提示词开始。可解压后导入 JSON 回放。
     时域和 Bode 图各占一整行。波形末段长时间贴轨时，报告附前 32 点放大图和起始采样表。
     若上限交点后增益回升或所有输入均报 0 mV，界面保留插值结果并标为待复核。
   - 导出的 `sweep-2019d-*.csv` 和 `session-2019d-*.json` 可以直接重新导入：
     扫频 CSV 恢复 Bode 图、频点表和 −3 dB 统计；会话 JSON 额外恢复波形、
     RIN/ROUT、固件版本与当时的扫频参数。
   - 扫频 CSV 同时兼容固件 5 列（`freq_hz,...,phase_deg`）和上位机 7 列
     （末尾多 `host_gain_db,host_cutoff_hz`）。统计量按频点重算，不采用文件里
     可能过期的截止频率列。
   - 导入只在本页回放，不会下发到设备，也不会改写设备的扫频参数；会话里的
     VREF / 前端系数只用于换算该记录的波形。连接串口后收到的新数据会覆盖导入
     内容；断开串口时可点“运行诊断”用导入的扫频 + R/O 做本机复核。
   - 文件格式错误、没有有效频点或没有可显示数据时，日志区给出中文原因，页面
     保留上一次的数据。

## 开发

```bash
pnpm --dir host typecheck   # tsc --noEmit
pnpm --dir host test        # node --test
pnpm --dir host dev         # --watch 启动服务器
```

Native TypeScript 约束（见 `tsconfig.json`）：

- 只用可擦除语法：不要用 `enum`、`namespace`、参数属性、装饰器。
- 相对 import 必须带 `.ts` 扩展名。
- 浏览器和 Node 测试共用 `src/core/`；核心不得 import Node 或 DOM API。
- 浏览器端不能直接运行 TS，服务器用 `node:module.stripTypeScriptTypes()` 按请求
  去类型；因此没有 esbuild/tsc 产物，也没有 `dist/`。

## 目录

```text
host/
├── src/core/       共享协议、拼帧、命令队列、波形/扫频分析（纯 TS）
├── src/server.ts   Node 本地静态服务器
├── src/shared/     默认参数
├── web/            浏览器 UI、Web Serial、uPlot 图表
└── test/           node:test 单元测试
```

## 故障排查

- **没有弹出端口选择**：确认使用 Chrome/Edge，页面是 `http://127.0.0.1` / `localhost`，
  不是 `file://`。
- **看不到 COM 口**：安装 STM32 VCP 驱动，换 USB 线/口，检查设备管理器。
- **打开失败 / 端口忙**：关闭 VOFA+、PuTTY、串口助手等占用同一 COM 口的程序。
- **控制无响应**：确认固件已包含 `host_link`，并在连接后点一次 `V` / `?`；
  超时 1 s 说明设备没有回 `@...`。
- **Firefox / Safari**：不支持 Web Serial，请用 Chrome/Edge。
- **Node 提示 ExperimentalWarning**：`stripTypeScriptTypes` 是实验 API，不影响功能。
