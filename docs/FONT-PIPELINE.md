# TFT 字体与平滑渲染流水线

本文记录 1.8 寸 160×128 TFT（ST7735S）上的字体、子像素渲染和抗锯齿曲线实现。
硬件实拍尚未完成，详见文末 L5 缺项。

## 1. 组件

```text
assets/fonts/HarmonyOS_Sans_SC_ui.ttf
assets/fonts/JetBrainsMapleMono-Regular-latin.woff2
        │  scripts/gen_font.py（构建期，fontTools 子集 + Pillow/FreeType 光栅化）
        ▼
app/inc/ui_font_pack.h / app/src/ui_font_pack.c   4-bit 子像素 alpha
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

- **中文与比例 Latin**：HarmonyOS Sans SC，11 px，比例步进。
- **等宽场合**：JetBrains Maple Mono，10 px，固定 6 px 步进，保持
  `%-26s`、`%5d` 这些原有布局不变。
- **字号**：两套字体的行高都按 12 px 排版；ASCII 6 px，中文 12 px。
- **子集**：ASCII `0x20..0x7E` + `assets/fonts/ui_chars.txt` 里的汉字。
  当前 95 个 ASCII + 187 个总码点，编译后字库约 50 KB Flash。

## 2. 子像素与灰度回退

`ui_font_pack.c` 中每个字形按 **3× 水平分辨率** 保存覆盖率，纵向仍是
12 px，每个子像素 4 bit alpha。渲染时：

- `subpixel = true`：把三个子像素分别当作 R/G/B 覆盖，按通道混合 RGB565；
- `subpixel = false`：三个子像素取平均，得到灰度抗锯齿；
- `UI_SUBPIXEL_ORDER = 0` 为 RGB 条纹，`1` 为 BGR 条纹；
- `UI_TEXT_SUBPIXEL = 1` 启用次像素，`0` 改为灰度抗锯齿；
- 两者都可在 `platformio.ini` 用 `-D...` 覆盖。

如果实板出现明显红/蓝色边，先确认面板子像素顺序；多数 1.8 寸 IPS 是
RGB 条纹。若无法确认，先加 `-DUI_TEXT_SUBPIXEL=0` 切灰度抗锯齿，或把
`UI_SUBPIXEL_ORDER` 改成 1。

## 3. 帧缓冲与抗锯齿

`ui.c` 静态持有 `uint16_t s_frame_buffer[160*128]`（40 KB）。所有 UI
绘制先写内存，`lcd_present()` 只把脏矩形按 RGB565 大端发给屏幕：

- `lcd_fill` / `lcd_draw_point`：直接写帧缓冲，合并脏矩形；
- `lcd_draw_line`：帧缓冲模式下走 Xiaolin Wu 抗锯齿直线，按覆盖率混合；
- `lcd_show_string`：UTF-8 混排，ASCII 用 JetBrains、中文用 HarmonyOS；
- `lcd_show_text`：强制 HarmonyOS 比例字体（标题、中文短语）；
- `lcd_begin_batch` / `lcd_end_batch`：Bode 页一次提交，避免每条线都
  触发一次 SPI 传输。

RAM 从 22.6 KB 增加到 63576 B（128 KB 的 48.5%），Flash 从 71.7 KB
增加到 118560 B（512 KB 的 22.6%）。SPI 仍按脏矩形传输，静态页面不会
每帧重发整屏。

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
2. Pillow 以 3× 水平分辨率渲染每个字形，纵向 3× 后按 3 行平均回 12 px；
3. 4-bit 量化、按行打包，生成 `ui_glyph_t` 表和位图；
4. 二进制搜索表按码点升序排列。

缺少 `fontTools` / `Pillow` 的机器会跳过生成，直接使用仓库里已提交的
`ui_font_pack.c`，不会阻断 `pio run`。

## 5. UI 使用约定

- 数值、频率、表格继续用 `lcd_set_font(FONT_UI_MONO)`，保持 6 px 等宽；
- 标题、故障名、中文状态用 `lcd_set_font(FONT_UI_TEXT)` +
  `lcd_show_text`；
- `lcd_print` 的 `%s` 宽度按 **字节** 计算，中文不要放进 `%-26s` 这类
  定宽格式；需要中文时单独 `lcd_show_text` 到固定 x；
- 新增中文后必须把汉字补进 `assets/fonts/ui_chars.txt`，再重新生成；
- `FONT_1206/1608/2412/3216` 旧 1bpp 字模仍保留为回退，UI 已不再使用。

## 6. L5 实板待验证

- 面板子像素顺序（RGB/BGR）与红蓝色边；
- 11 px HarmonyOS 在 1.8 寸屏上的可读性、中文断行与 12 px 行距；
- 10 px JetBrains Mono 的 6 px 步进是否与原 6×12 字模对齐；
- Wu 抗锯齿曲线在 SPI 刷新下的实际观感与扫频页刷新时间；
- 40 KB 帧缓冲对栈/堆余量和 DMA/USB 并发的影响（当前为静态数组，
  不占栈）；
- 若颜色边不可接受，加 `-DUI_TEXT_SUBPIXEL=0` 切灰度抗锯齿，或调整 `UI_SUBPIXEL_ORDER`。
