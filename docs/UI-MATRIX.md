# TFT 界面与故障显示矩阵（模拟工作环境）

本文模拟一套 2019D 测试台，覆盖测试过程中会出现的全部 TFT 页面：
就绪、单次采集结果、扫频进度、Bode、扫频摘要、故障诊断、双击测试和
五类错误页。16 种故障态在结果页、Bode、摘要和故障页各有一列。

> **这些图不是实拍照片。** 它们由当前固件的 `Core/Src/ui.c` 在主机上
> 渲染到 160×128 RGB565 缓冲，故障特征取 [被测放大器分析](DUT-ANALYSIS.md)
> 的 ngspice 标称表。实板的 β、Vcc、通道增益和 C3 容差会让数值有偏差，
> 真实结论仍以 L5 实板 `@FAULT` 和照片为准。

## 1. 模拟测试台与流程

```text
12 V / 5 V 电源
      │
      ├─ AD9959 CH0 ──► 三板前端 RF1 ──► DUT Ui
      │                                   │
      │                              R1/R2 基极分压
      │                              R3 集电极 / R4 发射极
      │                              C1/C2/C3
      │                                   │
      └─ XPulse P3 ── FE_CTRL/BE_CTRL ◄──┤
                      CH1 ◄── 前端 ───────┤
                      CH2 ◄── 后端 ◄──────┘
                      ST-Link / USB CDC / 1.8" TFT
```

- DUT 跳线 `H1–H4=2`、`HC1–HC3=2` 为正常态；拔跳线/换 0 Ω 模拟 R1–R4
  开路/短路，C1–C3 用插座替换，翻倍换 2× 电容。
- 每次只改一个元件；重新上电回到就绪页，再按 `F`（或上位机“运行诊断”）。
  诊断约 1 s，结束后显示故障页。
- 页面流程：

```text
上电 → 就绪
     → 短按 KEY1 / C → 单次采集结果
     → 长按 KEY1 / S → 扫频进度 → Bode → 扫频摘要
     → F / 上位机“运行诊断” → 故障诊断
     → T 1 → 双击测试
     → 任一测量失败 → 错误页（DDS/ACQ/TIMEOUT/SIGNAL/RANGE）
```

## 2. 共享页面

![共享页面矩阵](images/ui-matrix/shared-pages.png)

| 文件 | 页面 | 说明 |
| --- | --- | --- |
| `00-home` | 就绪 | 标题“电路特性测试仪”，底部“就绪” |
| `01-progress` | 扫频进度 | 百分比、频率、点数、增益、相位、上下限、对数点数 |
| `02-click` | 双击测试 | 阈值/上次/结果/次数，长按退出 |
| `03-bode-fit` | Bode（拟合高亮） | 长按切换后拟合曲线亮蓝、原始折线变暗 |
| `10-error-dds` | 错误页 | DDS 未就绪及 AD9959 排查 |
| `11-error-acq` | 错误页 | ADC/DMA 启动失败 |
| `12-error-timeout` | 错误页 | 采集超时 |
| `13-error-signal` | 错误页 | 无输入信号 |
| `14-error-range` | 错误页 | 扫频范围非法 |

## 3. 单次采集结果页

![单次采集结果矩阵](images/ui-matrix/result-matrix.png)

- CH1 固定 5 mV，CH2 按该故障的中频增益换算；C1 开路时 CH1/CH2 都为 0，
  GAIN/PHASE 显示 `----`。
- 死区故障（R1/R2/R3 短路等）CH2 为 0 mV，GAIN 显示负的大量级或 `----`。
- 正常态 CH2≈778 mV、+43.8 dB；R2 开路/R4 短路为 34 mV、+16.6 dB。

## 4. Bode 页

![Bode 页矩阵](images/ui-matrix/bode-matrix.png)

- 绿色 2 px 为原始测量折线，蓝色 1 px 为拟合曲线。为了让评审图能看清
  拟合线，合成原始数据加了约 ±1.5 dB 纹波。
- 长按切换后的“拟合高亮”见
  [03-bode-fit](images/ui-matrix/shared/03-bode-fit.png)：拟合线亮蓝 2 px，
  原始折线变暗。
- 正常态是 31 点带通；C2 开路近似平坦，C2 翻倍低频段抬高；C3 翻倍在
  高频端明显下落，截止频率约 88 kHz。
- 增益低于 −110 dB 的频点会被 `ui_bode_point_valid()` 丢弃。R3 短路
  （`06-r3-short`）的 31 个点全部低于该阈值，`ui_show_sweep_bode()`
  返回 false；**固件主循环会回退到扫频摘要页**，矩阵也按此回退，所以该格
  显示摘要而不是黑屏。这不是 MCU 被短路烧毁。

## 5. 扫频摘要页

![扫频摘要矩阵](images/ui-matrix/summary-matrix.png)

- 显示点数、中频增益、截止频率、上下限和对数点数。
- 正常态截止频率高于 100 kHz，显示 `截止: ----`；C3 翻倍显示 `88.0k`
  附近；死区故障的中频增益可能显示 `----`。

## 6. 故障诊断页与 16 故障态

![故障诊断页矩阵](images/ui-matrix/fault-matrix.png)

| # | 注入故障 | TFT 故障页 | 期望 code | RIN Ω | ROUT Ω | 中频 dB | 低频滚降 dB | 高频跌落 dB |
| - | -------- | ---------- | --------- | ----: | -----: | -----: | ---------: | ---------: |
| 0 | 正常 | [未检出故障](images/ui-matrix/fault/00-none.png) | `NONE` | 2161 | 1927 | 43.84 | 9.30 | 0.31 |
| 1 | R1 开路 | [R1 开路](images/ui-matrix/fault/01-r1-open.png) | `R1_OPEN` | 15000 | 2000 | −51.88 | 58.69 | −24.07 |
| 2 | R1 短路 | [R1 短路](images/ui-matrix/fault/02-r1-short.png) | `R1_SHORT` | 16 | 4 | −125.71 | 39.09 | −21.37 |
| 3 | R2 开路 | [R2 开路/R4 短路](images/ui-matrix/fault/03-r2-open.png) | `R2O_R4S` | 31 | 26 | 16.60 | 18.27 | −0.31 |
| 4 | R2 短路 | [R2 短路](images/ui-matrix/fault/04-r2-short.png) | `R2_SHORT` | 16 | 2000 | −155.92 | 118.69 | −48.51 |
| 5 | R3 开路 | [R3 开路](images/ui-matrix/fault/05-r3-open.png) | `R3_OPEN` | 138 | 66 | −16.97 | 0.00 | 3.47 |
| 6 | R3 短路 | [R3 短路](images/ui-matrix/fault/06-r3-short.png) | `R3_SHORT` | 2244 | 0 | −141.80 | 9.62 | −0.04 |
| 7 | R4 开路 | [R4 开路](images/ui-matrix/fault/07-r4-open.png) | `R4_OPEN` | 11121 | 2000 | −51.09 | 58.69 | −24.07 |
| 8 | R4 短路 | [R2 开路/R4 短路](images/ui-matrix/fault/08-r4-short.png) | `R2O_R4S` | 25 | 16 | 16.51 | 18.34 | −0.31 |
| 9 | C1 开路 | [C1 开路](images/ui-matrix/fault/09-c1-open.png) | `C1_OPEN` | 0¹ | 1918 | −77.92 | 56.95 | −23.00 |
| 10 | C1 翻倍 | [未检出故障 + 不可观测提示](images/ui-matrix/fault/10-c1-double.png) | `NONE`² | 2159 | 1927 | 43.84 | 9.21 | 0.31 |
| 11 | C2 开路 | [C2 开路](images/ui-matrix/fault/11-c2-open.png) | `C2_OPEN` | 10533 | 1999 | 5.86 | 0.00 | 0.37 |
| 12 | C2 翻倍 | [C2 容量翻倍](images/ui-matrix/fault/12-c2-double.png) | `C2_DOUBLE` | 2106 | 1924 | 43.84 | 4.72 | 0.33 |
| 13 | C3 开路 | [C3 开路](images/ui-matrix/fault/13-c3-open.png) | `C3_OPEN` | 2161 | 1927 | 43.85 | 9.31 | −0.04 |
| 14 | C3 翻倍 | [C3 容量翻倍](images/ui-matrix/fault/14-c3-double.png) | `C3_DOUBLE` | 2161 | 1927 | 43.82 | 9.29 | 1.18 |
| 15 | 数据不足 | [证据不足](images/ui-matrix/fault/15-unknown.png) | `UNKNOWN` | 0 | 0 | 0.00 | 0.00 | 0.00 |

¹ C1 开路时输入阻抗超出 1 GΩ，固件 `@FAULT` 的 `rin` 上报 0，TFT 显示 `RIN 0`。
² C1 翻倍在 100 Hz 以上不可观测，算法返回 `NONE` 并置 `flags & 1`；TFT 页显示
“C1 翻倍不可观测”，不硬猜成其它电容。

### 6.1 结果解读

- **R2 开路 / R4 短路**：两者都是饱和态，端口特征几乎重合，统一显示
  `R2 开路/R4 短路` 并标注“结果存在歧义”；现场先查 R2/H2，再查 R4/H4。
- **C1 翻倍**：正常页带“C1 翻倍不可观测”，是 100 Hz–100 kHz 扫频的
  物理限制，不是漏检。
- **C3 开路**：中频/低频正常，仅高频跌落接近 0；没有正常基线时置信度
  只有 62%，实板需先记录一次正常基线再复测。
- **UNKNOWN**：没有足够扫频点/RIN/ROUT 时显示“证据不足”。

## 7. 重新生成

```bash
./scripts/gen-ui-matrix.sh
```

脚本用主机 GCC 编译 `tests/host/test_ui_render.c`，先跑
`--fault-matrix` 再跑 `--ui-matrix`，最后用 ImageMagick 拼成
`fault/result/bode/summary` 四张 4×4 矩阵和一张 3×3 共享页矩阵。
需要 `gcc`、ImageMagick 的 `convert`/`montage`，不需要开发板。

故障特征表在 `tests/host/test_ui_render.c` 的 `s_fault_matrix[]`；改 UI、
模板或字体后重新运行即可同步全部图片。实板测试仍应以 `@FAULT` 原始字段
和实际 TFT 照片为准。
