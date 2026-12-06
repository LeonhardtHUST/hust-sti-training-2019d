# 故障诊断 TFT 显示矩阵（模拟工作环境）

本文模拟一个实际测试台：DUT 板已经接好三板前端 / 9013 放大器 / 后端，
测试仪通过 `Ui` / `Uo` 两个端口连接，操作者逐一在 R1–R4、C1–C3 上注入
开路、短路或容量翻倍，按 `F` 后记录 TFT 的故障页。

> 结果页、Bode、摘要、共享页和错误页的矩阵见
> [TFT 全界面显示矩阵](UI-MATRIX.md)。

> **这些图不是实拍照片。** 它们由当前固件的 `Core/Src/ui.c` 故障页在主机上
> 渲染到 160×128 RGB565 缓冲，故障特征取 [被测放大器分析](DUT-ANALYSIS.md)
> 的 ngspice 标称表。实板的 β、Vcc、通道增益和 C3 容差会让数值有偏差，
> 真实结论仍以 L5 实板 `@FAULT` 为准。

![故障诊断 TFT 显示矩阵](images/fault-matrix/fault-matrix.png)

## 1. 模拟测试台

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

- DUT 跳线：`H1–H4=2`、`HC1–HC3=2` 为正常态；拔掉跳线或换 0 Ω 跳线模拟
  R1–R4 开路/短路；C1–C3 用插座替换，开路即拔掉，翻倍换 2× 电容。
- 每次只改一个元件；改完后重新上电，等待 TFT 回到就绪页，再按 `F`
  （或上位机点“运行诊断”）。诊断序列约 1 s，结束后直接显示故障页。
- 记录 `@FAULT` 的 `code/conf/rin/rout/mid/shape/hf`，与 TFT 页对照。

## 2. 显示矩阵

| # | 注入故障 | TFT 故障页 | 期望 code | RIN Ω | ROUT Ω | 中频 dB | 低频滚降 dB | 高频跌落 dB |
| - | -------- | ---------- | --------- | ----: | -----: | -----: | ---------: | ---------: |
| 0 | 正常 | [未检出故障](images/fault-matrix/00-none.png) | `NONE` | 2161 | 1927 | 43.84 | 9.30 | 0.31 |
| 1 | R1 开路 | [R1 开路](images/fault-matrix/01-r1-open.png) | `R1_OPEN` | 15000 | 2000 | −51.88 | 58.69 | −24.07 |
| 2 | R1 短路 | [R1 短路](images/fault-matrix/02-r1-short.png) | `R1_SHORT` | 16 | 4 | −125.71 | 39.09 | −21.37 |
| 3 | R2 开路 | [R2 开路/R4 短路](images/fault-matrix/03-r2-open.png) | `R2O_R4S` | 31 | 26 | 16.60 | 18.27 | −0.31 |
| 4 | R2 短路 | [R2 短路](images/fault-matrix/04-r2-short.png) | `R2_SHORT` | 16 | 2000 | −155.92 | 118.69 | −48.51 |
| 5 | R3 开路 | [R3 开路](images/fault-matrix/05-r3-open.png) | `R3_OPEN` | 138 | 66 | −16.97 | 0.00 | 3.47 |
| 6 | R3 短路 | [R3 短路](images/fault-matrix/06-r3-short.png) | `R3_SHORT` | 2244 | 0 | −141.80 | 9.62 | −0.04 |
| 7 | R4 开路 | [R4 开路](images/fault-matrix/07-r4-open.png) | `R4_OPEN` | 11121 | 2000 | −51.09 | 58.69 | −24.07 |
| 8 | R4 短路 | [R2 开路/R4 短路](images/fault-matrix/08-r4-short.png) | `R2O_R4S` | 25 | 16 | 16.51 | 18.34 | −0.31 |
| 9 | C1 开路 | [C1 开路](images/fault-matrix/09-c1-open.png) | `C1_OPEN` | 0¹ | 1918 | −77.92 | 56.95 | −23.00 |
| 10 | C1 翻倍 | [未检出故障 + 不可观测提示](images/fault-matrix/10-c1-double.png) | `NONE`² | 2159 | 1927 | 43.84 | 9.21 | 0.31 |
| 11 | C2 开路 | [C2 开路](images/fault-matrix/11-c2-open.png) | `C2_OPEN` | 10533 | 1999 | 5.86 | 0.00 | 0.37 |
| 12 | C2 翻倍 | [C2 容量翻倍](images/fault-matrix/12-c2-double.png) | `C2_DOUBLE` | 2106 | 1924 | 43.84 | 4.72 | 0.33 |
| 13 | C3 开路 | [C3 开路](images/fault-matrix/13-c3-open.png) | `C3_OPEN` | 2161 | 1927 | 43.85 | 9.31 | −0.04 |
| 14 | C3 翻倍 | [C3 容量翻倍](images/fault-matrix/14-c3-double.png) | `C3_DOUBLE` | 2161 | 1927 | 43.82 | 9.29 | 1.18 |
| 15 | 数据不足 | [证据不足](images/fault-matrix/15-unknown.png) | `UNKNOWN` | 0 | 0 | 0.00 | 0.00 | 0.00 |

¹ C1 开路时输入阻抗超出 1 GΩ，固件 `@FAULT` 的 `rin` 上报 0，TFT 显示 `RIN 0`。
² C1 翻倍在 100 Hz 以上不可观测，算法返回 `NONE` 并置 `flags & 1`；TFT 页显示
“C1 翻倍不可观测”，不硬猜成其它电容。

## 3. 结果解读

- **显示页字段**：故障名、置信度、次优置信度、RIN/Rout、中频增益、
  低频滚降（`mid − gain(100 Hz)`）、高频跌落（`gain(3 kHz) − gain(50 kHz)`）、
  歧义/不可观测提示、长按返回。
- **R2 开路 / R4 短路**：两者都是饱和态，端口特征几乎重合，统一显示
  `R2 开路/R4 短路` 并在页内标注 `结果存在歧义`；现场先查 R2/H2，再查 R4/H4。
- **C1 翻倍**：正常页会带 `C1 翻倍不可观测`，这是当前 100 Hz–100 kHz
  扫频的物理限制，不是漏检。
- **C3 开路**：中频/低频都正常，仅高频跌落接近 0；没有正常基线时置信度
  只有 62%，实板需要先记录一次正常基线再复测。
- **UNKNOWN**：没有足够扫频点/RIN/ROUT 时显示“证据不足”，不把噪声硬塞
  进某个故障模板。

## 4. 生成与复现

```bash
# 主机渲染，不接板；需要 gcc + ImageMagick
./scripts/gen-fault-matrix.sh
```

脚本会：

1. 用 `tests/host/test_ui_render.c --fault-matrix` 调用当前 `ui.c` 的
   `ui_show_fault()`；
2. 把 16 个 160×128 RGB565 页面转成 PNG；
3. 用 ImageMagick 拼成 4×4 的 `fault-matrix.png`。

故障特征表在 `tests/host/test_ui_render.c` 的 `s_fault_matrix[]`，改模板或
UI 后重新运行即可同步文档。实板测试时仍应以 `@FAULT` 原始字段和实际
TFT 照片为准；本矩阵用于评审“故障 → 显示”的映射是否完整、可读。
