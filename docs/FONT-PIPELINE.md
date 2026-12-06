# TFT 字体与平滑渲染流水线

本文记录 1.8 寸 160×128 TFT（ST7735S，约 114 PPI）上的字体、混合
抗锯齿和曲线绘制实现。硬件实拍尚未完成，详见文末 L5 缺项。

## 1. 组件

```text
assets/fonts/HarmonyOS_Sans_SC_Medium_ui.ttf
assets/fonts/JetBrainsMapleMono-Regular-latin.woff2
        │  scripts/gen_font.py（构建期，fontTools 子集 + FreeType 最终尺寸 hint）
        ▼
app/inc/ui_font_pack.h / app/src/ui_font_pack.c   1-bit mono + 8-bit gray
        │
        ▼
app/src/ui_text.c         UTF-8 解码、字形查找、RGB565 混合
        │
        ▼
app/src/lcd_core.c        160×128 RGB565 帧缓冲、脏矩形、Wu 抗锯齿线
        │
        ▼
UI（Core/Src/ui.c）       HarmonyOS 标题/故障页 + JetBrains 等宽数值
```

- **中文与比例 Latin**：HarmonyOS Sans SC Medium，12 px，比例步进。
- **等宽场合**：JetBrains Maple Mono Regular，10 px，固定 6 px 步进，
  保持 `%-26s`、`%5d` 这些原有布局不变。
- **字号**：两套字体的行高都按 12 px 排版；ASCII 6 px，中文 12 px。
- **子集**：ASCII `0x20..0x7E` + `assets/fonts/ui_chars.txt` 里的汉字。
  当前 95 个 ASCII + 156 个汉字（251 个总码点），编译后字库约 43 KB Flash。

## 2. 混合渲染：1-bit mono + 8-bit 灰度

1.8 寸 128×160 面板的对角线约 205 px，PPI≈114；12 px 汉字的笔画只有
1–2 px。这个尺度下，**子像素渲染的收益很小，但色边非常明显**：需要准确
的 RGB/BGR 顺序、LCD 滤波和 gamma 校正，否则实拍就是红/绿/蓝色边。
因此当前字库不再使用 3× 下采样 + 子像素，而是：

- **ASCII / 数值**：FreeType 在最终 10 px 尺寸上以 `FT_LOAD_TARGET_MONO`
  渲染成 **1-bit** 位图。每个像素非黑即白，没有灰边；适合数字、单位、
  表格和固定 6 px 步进。
- **中文 / 比例 Latin**：FreeType 在最终 12 px 尺寸上以
  `FT_LOAD_TARGET_LIGHT` 渲染成 **8-bit 灰度**。笔画有轻 hint，边缘保留
  少量灰度，避免 12 px 汉字糊成一团。
- `ui_text_draw` 按 `ui_font_face_t.format` 分支：
  `format=2` 1-bit mono，`format=0` 8-bit gray；`format=1` 预留给未来的
  LCD 子像素字库。
- `UI_TEXT_SUBPIXEL` / `UI_SUBPIXEL_ORDER` / `UI_TEXT_MONOCHROME` 仍保留，
  但当前字库不使用子像素；`UI_TEXT_MONOCHROME` 只影响 8-bit 灰度面。

**这不是“屏幕坏了”，也不是单纯 PPI 低**：色边来自之前的子像素算法，
发虚来自 3× 下采样再平均。现在改为最终尺寸 hint + 1-bit/8-bit 混合，
在 114 PPI 上优先保证边缘锐度；中文仍会比 ASCII 柔和，这是低 PPI 的
物理限制。

## 3. 帧缓冲与抗锯齿

`ui.c` 静态持有 `uint16_t s_frame_buffer[160*128]`（40 KB）。所有 UI
绘制先写内存，`lcd_present()` 只把脏矩形按 RGB565 大端发给屏幕：

- `lcd_fill` / `lcd_draw_point`：直接写帧缓冲，合并脏矩形；
- `lcd_draw_line`：原始测量折线，帧缓冲模式下仍走硬边 Bresenham；
- `lcd_draw_line_aa`：仅拟合曲线使用 Xiaolin Wu 抗锯齿；
- `lcd_show_string`：UTF-8 混排，ASCII 用 JetBrains、中文用 HarmonyOS；
- `lcd_show_text`：强制 HarmonyOS 比例字体（标题、中文短语）；
- `lcd_begin_batch` / `lcd_end_batch`：Bode 页一次提交，避免每条线都
  触发一次 SPI 传输。

RAM 从 22.6 KB 增加到 63576 B（128 KB 的 48.5%），Flash 为 111040 B
（512 KB 的 19.2%，含字库与故障诊断）。SPI 仍按脏矩形传输，静态页面
不会每帧重发整屏。

## 4. 构建期子集化

`platformio.ini`：

```ini
extra_scripts =
  pre:scripts/pio_font.py
```

`pio_font.py` 在 `ui_chars.txt` 或字体文件比生成文件新时运行：

```bash
python3 scripts/gen_font.py
```

生成器流程：

1. `fontTools.subset` 只保留 ASCII + `ui_chars.txt` 的码点；
2. FreeType 在 **最终像素尺寸** 上加载字形：
   - mono：`FT_LOAD_TARGET_MONO` + `FT_LOAD_RENDER`，1-bit 打包；
   - text：`FT_LOAD_TARGET_LIGHT` + `FT_LOAD_RENDER`，8-bit alpha；
3. 按 12 px 行高、基线 9/10 px 贴进 cell，生成 `ui_glyph_t` 表和位图；
4. 二进制搜索表按码点升序排列。

缺少 `fontTools` / `freetype-py` 的机器会跳过生成，直接使用仓库里已提交的
`ui_font_pack.c`，不会阻断 `pio run`。

## 5. UI 使用约定

- 数值、频率、表格继续用 `lcd_set_font(FONT_UI_MONO)`，保持 6 px 等宽；
- 标题、故障名、中文状态用 `lcd_set_font(FONT_UI_TEXT)` +
  `lcd_show_text`；
- `lcd_print` 的 `%s` 宽度按 **字节** 计算，中文不要放进 `%-26s` 这类
  定宽格式；需要中文时单独 `lcd_show_text` 到固定 x；
- 新增中文后必须把汉字补进 `assets/fonts/ui_chars.txt`，再重新生成；
- 结果页数值列固定为 `9 字符标签 + 6 字符右对齐数值 + 3 字符左对齐单位`，
  保证 mV/deg/dB 从同一列开始；
- mono 面的 `0` 使用自绘 5×8 **斜线零**（`/`），与其它数字同宽；
  不再使用会看成 `-`/`θ` 的横杠或大椭圆；
- `FONT_1206/1608/2412/3216` 旧 1bpp 字模仍保留为回退，UI 已不再使用。

## 6. L5 实板待验证

- 1-bit ASCII 在实板上是否足够锐利、是否有锯齿感；
- 12 px HarmonyOS Medium 8-bit 灰度的中文可读性、断行与 12 px 行距；
- 10 px JetBrains Mono Regular 的 6 px 步进是否与原 6×12 字模对齐；
- 原始折线硬边 + 拟合曲线抗锯齿的实际观感与扫频页刷新时间；
- 40 KB 帧缓冲对栈/堆余量和 DMA/USB 并发的影响（当前为静态数组，
  不占栈）；
- 若 1-bit ASCII 太硬，可把 mono 面改回 `FT_LOAD_TARGET_LIGHT` 的 8-bit 灰度；若中文仍糊，优先考虑换 320×240 的 2.0 寸屏，而不是继续加 AA。
