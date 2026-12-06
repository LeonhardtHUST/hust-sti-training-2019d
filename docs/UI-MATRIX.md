# TFT 全界面显示矩阵（模拟工作环境）

上一版只给了故障诊断页；这次把测试过程中会看到的 **就绪、单次采集结果、
扫频进度、Bode、扫频摘要、故障诊断、双击测试、错误页** 都渲染出来，
形成按故障态排列的界面矩阵。

> 这些图不是实拍照片。它们由当前固件的 `Core/Src/ui.c` 在主机上渲染到
> 160×128 RGB565 缓冲，故障特征取 [被测放大器分析](DUT-ANALYSIS.md) 的
> ngspice 标称表。实板的 β、Vcc、通道增益和 C3 容差会让数值有偏差，
> 真实结论仍以 L5 实板 `@FAULT` 和照片为准。

## 1. 模拟流程

```text
上电
 ├─ 就绪页
 ├─ 短按 KEY1 / C ──► 单次采集结果页
 ├─ 长按 KEY1 / S ──► 扫频进度页 ──► Bode 页 ──► 扫频摘要页
 ├─ F / 上位机“运行诊断” ──► 故障诊断页
 ├─ T 1 ──► 双击测试页
 └─ 任一测量失败 ──► 错误页（DDS / ACQ / TIMEOUT / SIGNAL / RANGE）
```

故障注入方式与测试台见 [故障诊断 TFT 显示矩阵](FAULT-MATRIX.md) §1：
DUT 接三板前端 / 9013 / 后端，逐一改 R1–R4、C1–C3，记录 `@FAULT` 和各页
TFT 显示。

## 2. 共享页面

![共享页面矩阵](images/ui-matrix/shared-pages.png)

| 文件 | 页面 | 说明 |
| --- | --- | --- |
| `00-home` | 就绪 | 标题“电路特性测试仪”，底部“就绪” |
| `01-progress` | 扫频进度 | 百分比、频率、点数、增益、相位、上下限、对数点数 |
| `02-click` | 双击测试 | 阈值/上次/结果/次数，长按退出 |
| `03-bode-fit` | Bode（拟合高亮） | 长按切换后拟合曲线亮蓝、原始折线变暗，用于确认拟合线存在 |
| `10-error-dds` | 错误页 | DDS 未就绪及 AD9959 排查 |
| `11-error-acq` | 错误页 | ADC/DMA 启动失败 |
| `12-error-timeout` | 错误页 | 采集超时 |
| `13-error-signal` | 错误页 | 无输入信号 |
| `14-error-range` | 错误页 | 扫频范围非法 |

## 3. 单次采集结果页（16 故障态）

![单次采集结果矩阵](images/ui-matrix/result-matrix.png)

- CH1 固定为 5 mV，CH2 按该故障的中频增益换算；C1 开路时 CH1/CH2 都为 0，
  GAIN/PHASE 显示 `----`。
- 死区故障（R1 短路、R2 短路、R3 短路等）CH2 为 0 mV，GAIN 显示负的
  大量级或 `----`，与“没有输出”一致。
- 正常态 CH2≈778 mV、中频增益 +43.8 dB；R2 开路/R4 短路为 34 mV、+16.6 dB。

## 4. Bode 页（16 故障态）

![Bode 页矩阵](images/ui-matrix/bode-matrix.png)

拟合高亮示例：[03-bode-fit](images/ui-matrix/shared/03-bode-fit.png)。

- 曲线由故障特征合成：`mid`、低频滚降、高频跌落；界面本身的自动 dB
  量程、原始折线、拟合曲线、−3 dB 线、截止线和光标都是当前固件代码。
- 正常态是 31 点带通；C2 开路近似平坦，C2 翻倍低频段抬高；C3 翻倍在
  高频端明显下落，截止频率出现在 88 kHz 附近。
- 原始折线为绿色 2 px，拟合曲线为蓝色 1 px；为了让评审图里能看清拟合线，
  合成原始数据加了约 ±1.5 dB 纹波。共享页 `03-bode-fit` 是长按切换后的
  “拟合高亮”状态，拟合线为亮蓝 2 px、原始折线变暗。
- 增益低于 −110 dB 的频点会被 `ui_bode_point_valid()` 丢弃。R3 短路
  （`06-r3-short`）的 31 个点全部低于该阈值，`ui_show_sweep_bode()`
  返回 false；**固件主循环会回退到扫频摘要页**，矩阵也按此回退，所以该格
  显示摘要而不是黑屏。这不是 MCU 被短路烧毁；之前生成器漏了回退分支，
  已修正。

## 5. 扫频摘要页（16 故障态）

![扫频摘要矩阵](images/ui-matrix/summary-matrix.png)

- 显示点数、中频增益、截止频率、上下限和对数点数。
- 正常态截止频率高于 100 kHz，摘要显示 `截止: ----`；C3 翻倍显示
  `88.0k` 附近的截止；死区故障的中频增益可能显示 `----`。

## 6. 故障诊断页

故障诊断页的 16 态矩阵、R2 开路/R4 短路合并、C1 翻倍不可观测等说明见
[故障诊断 TFT 显示矩阵](FAULT-MATRIX.md)：

![故障诊断页矩阵](images/fault-matrix/fault-matrix.png)

## 7. 重新生成

```bash
# 结果页 + Bode + 摘要 + 共享页面
./scripts/gen-ui-matrix.sh

# 故障诊断页
./scripts/gen-fault-matrix.sh
```

两个脚本都用主机 GCC 编译 `tests/host/test_ui_render.c`，不需要开发板；
需要 ImageMagick 的 `convert` / `montage`。故障特征表在
`tests/host/test_ui_render.c` 的 `s_fault_matrix[]`，改 UI 或模板后重新
运行即可同步图片与文档。
