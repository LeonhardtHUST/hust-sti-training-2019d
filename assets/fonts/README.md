# 字体资源与许可

TFT UI 使用两套字体：

| 文件 | 用途 | 上游 |
| --- | --- | --- |
| `HarmonyOS_Sans_SC_Medium_ui.ttf` | 中文与比例 Latin（标题、故障名、状态词） | HarmonyOS Sans SC Medium，Huawei（按本工程字符集预子集，源字体 8.1 MB） |
| `JetBrainsMapleMono-Regular-latin.woff2` | 等宽 ASCII（数值、表格、日志） | JetBrains Maple Mono Regular（JetBrains Mono + Maple Mono 衍生） |
| `ui_chars.txt` | 需要保留的中文字符集合 | 本工程维护 |

## 为什么提交预子集字体

`scripts/gen_font.py` 会先用 fontTools 做字符子集，再用 FreeType 在最终
像素尺寸上做 hint：ASCII 1-bit、中文 8-bit 灰度，最后生成 C 数组。
HarmonyOS 源字体有 7.9 MB，直接入库太重；这里提交的是按 `ui_chars.txt`
预子集的 68 KB TTF。构建期仍会再次按字符集子集化并光栅化。生成的
`app/inc/ui_font_pack.h` 和 `app/src/ui_font_pack.c` 已提交，缺少
Python 依赖的机器也能直接编译。

新增 `ui_chars.txt` 里没有的汉字时，需要先用完整 HarmonyOS Sans SC 重新
生成这个预子集 TTF（或把完整 TTF 临时放到 `assets/fonts/` 并改
`gen_font.py` 的路径）。

## 重新生成

```bash
# Ubuntu / WSL
sudo apt-get install python3-fonttools python3-freetype
python3 scripts/gen_font.py
```

或直接 `pio run`：`scripts/pio_font.py` 在输入文件比生成文件新时自动调用
生成器；缺少依赖时打印警告并继续使用已提交的字库。

新增中文 UI 字符串后，把用到的汉字补进 `ui_chars.txt`，否则生成的子集里
没有该字形，屏幕上会显示 `?`。

## 许可

- **HarmonyOS Sans SC**：Huawei 发布的免费字体，允许在软件中嵌入和再分发；
  不得单独售卖字体文件。使用前请以 Huawei 官方 HarmonyOS Sans 许可文本为准。
- **JetBrains Maple Mono**：SIL Open Font License 1.1 衍生字体；保留上游
  JetBrains Mono / Maple Mono 的版权与许可声明。
- 本目录中的 TTF/woff2 仅作为本工程 UI 的嵌入资源；替换字体时必须同时更新
  本文件和 `docs/FONT-PIPELINE.md` 的许可说明。

字体文件不参与 STM32 的普通源码编译，只有子集化后的
`ui_font_pack.c` 进入镜像。
