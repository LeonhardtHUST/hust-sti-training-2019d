# hust-sti-training-2019d

从 `template-mcu-STM32G474VET6-XPulse` 最小模板派生的 STM32G474VET6 / X Pulse 工程，
使用 STM32CubeMX + PlatformIO + VS Code。

## 本仓库用途

本仓库是**软件四 / 软件五**（STM32G474 课程设计）的开发工作区，沿用上述最小模板的
架构与工具链。

- 软件四：TIM6 触发 ADC1 双通道规则组、DMA1 搬运 1600 个半字、按键去抖单次触发、
  积化和差算相位、1.8 寸 128x160 TFT（横屏 160x128）显示 mV 与 deg、
  USB CDC 向 VOFA+ 输出整帧数据。
- 软件五：AD9959 寄存器级驱动（FTW/ASF/相位/通道选择）、PD0–PD4 位翻转绑定、
  非阻塞扫频状态机、对数频点、增益与 -3 dB 截止频率、输入/输出电阻两步测量、
  LCD 摘要和 USB CSV 输出已实现。FE/BE PhotoMOS 由 PD5/PD6 控制，接线见
  [AD9959 与三板测量接线](docs/HARDWARE-WIRING.md)；实际幅度与通道增益仍需上板标定。

镜像的烧写与校验已在 2026-12-06 用 Windows OpenOCD 实测通过（`Verified OK`）；
软件四的 VREF/前端系数标定、波形与精度验收、屏幕/按键实际观察，以及软件五的
AD9959 实机联调仍属于 L5 硬件测试范围，未在本次代码工作中冒充完成。

- [软件四：双通道正弦参数测量](docs/software4.md)
- [软件五：AD9959 扫频与电路特性测试](docs/software5.md)
- [2019D 工程报告（实测、问题与下一步）](docs/REPORT-2019D.md)
- [被测放大器理论分析与故障范式](docs/DUT-ANALYSIS.md)
- [TFT 界面与故障显示矩阵](docs/UI-MATRIX.md)
- [TFT 字体与平滑渲染流水线](docs/FONT-PIPELINE.md)
- [架构说明](docs/architecture.md)
- [引脚与接线总表](docs/PINOUT.md)
- [上位机 USB CDC 协议](docs/HOST-PROTOCOL.md)
- [AD9959 与三板测量接线](docs/HARDWARE-WIRING.md)
- [LCD 2.54 飞线接线](docs/LCD-WIRING.md)
- [硬件实测缺项](docs/HARDWARE-TESTS.md)

## 目标平台

- 芯片：STM32G474VET6（LQFP100 封装，512 KB Flash，128 KB RAM）
- 开发板：XPulse / Penguins-G474
- 调试与烧录：ST-Link（SWD 接口）

## 需要的工具

- STM32CubeMX
- PlatformIO Core（`pio`）
- VS Code + PlatformIO + Cortex-Debug 扩展
- Node.js ≥ 22.13 + 包管理器（[Vite+](https://viteplus.dev/) 的 `vp`、`npm`、`pnpm` 任一）——
  提交信息校验与浏览器上位机的本地静态服务器，不参与固件编译
- Chrome / Edge（Windows 优先）—— 上位机通过 Web Serial 直接访问 USB CDC

## 编译

```bash
pio run
```

## 烧录

Windows 原生终端 / PowerShell：

```bash
pio run -t upload
```

WSL2 里直接跑会报 `Error: open failed`：WSL2 不直通 USB，PlatformIO 的
OpenOCD 看不到 ST-Link。二选一：

- Windows 侧安装 [usbipd-win](https://github.com/dorssel/usbipd-win)，把
  ST-Link `attach --wsl` 进 WSL，再执行 `pio run -t upload`。
- **推荐**：留在 WSL 里构建，用仓库的 npm 脚本调用 Windows 原生 OpenOCD
  （不需要 usbipd）：

  ```bash
  pnpm flash        # 先 pio run，再烧录
  pnpm flash:only   # 只烧已经构建好的 ELF
  # npm 同样可用：npm run flash / npm run flash:only
  ```

  `pnpm flash` 对应 `scripts/flash-wsl.sh`：在 WSL 里找 `pio`（也支持
  `PIO=/path/to/pio` 覆盖），构建后调用 `scripts/flash-windows.sh`。
  后者通过 WSL interop 执行 Windows 侧
  `%USERPROFILE%\.platformio\packages\tool-openocd\bin\openocd.exe`，
  构建产物仍在 WSL，USB 访问由 Windows 完成。

  > 2026-12-06 实测：STLINK V2J35S7、目标电压 4.86 V、512 KiB 双 bank，
  > `Verified OK`。这只证明镜像写入与校验通过，不代表屏幕、按键、DDS 和
  > 测量功能已经逐项观察。

> VS Code 的 **Remote - WSL** 只是把 UI 放在 Windows，扩展和终端仍在 WSL；
> PlatformIO 的 upload 还是 Linux 进程，**不能**直接使用 Windows 原生 USB。
> 要使用 Windows 原生 ST-Link，必须让烧录进程跑在 Windows（上面的脚本、
> Windows 侧 PlatformIO，或 STM32CubeProgrammer）。

## 上位机

浏览器上位机通过 Web Serial 直接打开板载 USB CDC，支持波形、扫频 Bode、
输入/输出电阻、CSV / 会话 JSON 的导出与回放、故障诊断和 `C/S/R/O/A/?/V`
控制命令；扫频参数与 KEY1 双击窗口可在运行期用 `W` / `D` 下发，`T` 进入
板载双击测试，`F` 自动执行 RIN → ROUT → 快扫并返回 `@FAULT`。Node 只负责
本地静态服务器，不接触串口。

```bash
pnpm --dir host install
pnpm --dir host start --open
```

然后访问 `http://127.0.0.1:8080/`。Windows 需要 Chrome/Edge 89+；连接前关闭 VOFA+、
PuTTY 等占用同一 COM 口的程序。协议见 [上位机 USB CDC 协议](docs/HOST-PROTOCOL.md)。

## 修改外设

在 STM32CubeMX 中打开 `template-mcu-minimal-STM32G474VET6-XPulse.ioc` → 调整时钟、引脚或外设 → 点 `Generate Code` 生成代码 → 执行 `pio run` 重新编译。

> CubeMX 生成代码时会顺带产出 `Drivers/` 和 `.mxproject`，这两个已在 `.gitignore` 中忽略，不会污染版本库；HAL 头文件实际取自 PlatformIO 的 `framework-stm32cubeg4` 包。

## 默认引脚与时钟

- 板载三色灯（LED2，共阳接 3V3、经 `RN1` 2 kΩ 限流，**低电平点亮**）：
  PC0 = 蓝、PC1 = 绿、PC2 = 红
- 用户按键 KEY1：PB8（即 BOOT0 脚，按下为高电平）；KEY2：硬件复位键（拉 NRST）
- 调试口 SWD：PA13 = SWDIO、PA14 = SWCLK（P1 排针 4 / 2 脚）
- 串口：PA9 = USART1_TX、PA10 = USART1_RX（P1 排针 1 / 3 脚，115200 8N1；当前 `.ioc` 未启用，
  固件日志与上位机走 USB CDC）
- 时钟：8 MHz HSE（PF0/PF1）+ PLL（M=2、N=85、R=2）→ **170 MHz** SYSCLK；
  另有 32.768 kHz LSE（PC14/PC15），需要时在 CubeMX 的 RCC 里启用

> 本仓库的 `.ioc` 已把 PC0 / PC1 / PC2 配成 `GPIO_Output`（`LED_B` / `LED_G` / `LED_R`，
> 初始电平为高即熄灭），PB8 配成 `GPIO_Input`（`KEY1`，板载 10 kΩ 下拉、生成代码为
> `GPIO_NOPULL`）；示例 `main()` 用 KEY1 的电平驱动红灯。`main.h` 里由 `.ioc` 生成的
> `KEY1_*` / `LED_*` 宏和 `xpulse.h` 的 `XPULSE_KEY_BOOT_*` / `XPULSE_LED_*` 指向同一批
> 引脚，**业务代码统一用后者**（语义明确，且在 CubeMX 里改 GPIO_Label 也不会撞名）。

## 板级引脚映射（`Core/Inc/xpulse.h`）

板上接线是固定的，所以把"信号 → 引脚"集中写进 `Core/Inc/xpulse.h`，代码里不再散落
`GPIO_PIN_x` / `GPIOx` 魔法数字。它是普通头文件，CubeMX **既不生成也不覆盖**；而对它的
`#include` 放在 `main.h` 的 `/* USER CODE BEGIN Includes */` 里，重新生成后依然保留。

命名沿用 CubeMX 的 `<NAME>_Pin` / `<NAME>_GPIO_Port` 形式，但统一加 `XPULSE_` 前缀，避免以后在
CubeMX 里给同一引脚另起 `GPIO_Label`（如 `.ioc` 里的 `LED_R`）时撞名。

**完整引脚表（LQFP100 脚号、`.ioc` 配置、P1/P2/P3/FPC1 位置、有效电平）见
[引脚与接线总表](docs/PINOUT.md)。** 常用信号速查：

| 功能 | 网络名 | 引脚 |
| --- | --- | --- |
| RGB 灯 | `LED_B/G/R` | PC0 / PC1 / PC2（共阳，低电平点亮） |
| 用户键 | `BOOT` / `KEY1` | PB8（BOOT0，板载 10 kΩ 下拉，按下为高） |
| 调试 | `SWDIO` / `SWCLK` | PA13 / PA14（P1-4 / P1-2） |
| USB CDC | `USB_DM` / `USB_DP` | PA11 / PA12 |
| ADC | `EXT_ADC_CH1/2` | PA0 / PA1（ADC1_IN1 / ADC1_IN2） |
| LCD | SPI2 + GPIO | PB13/PB15 + PA5/PA6/PA7/PB14 |
| AD9959 | `AD9959_*` | PD0–PD4 |
| 三板控制 | `FE_CTRL` / `BE_CTRL` | PD5 / PD6 |

> 板上的 USART1（PA9/PA10）、USART3（PC10/PC11）、I2C3（PC8/PC9）和 QSPI
> （PE10–PE15）网络已引出，但当前 `.ioc` **没有启用**；要用时先在 CubeMX 里配置。

用法：

```c
#include "main.h"   /* 已经间接包含 xpulse.h */

XPULSE_LED_ALL_OFF();      /* 先把三色灯全灭 */
XPULSE_LED_R_ON();         /* 点亮红灯（PC2） */
HAL_GPIO_TogglePin(XPULSE_LED_G_GPIO_Port, XPULSE_LED_G_Pin);
```

> `xpulse.h` 只负责"引脚在哪"，引脚模式/AF/上下拉仍由 `.ioc` 决定：例如要用 SPI2，
> 先在 CubeMX 里把 PB13/PB14/PB15 配成 SPI2，再到代码里引用 `XPULSE_EXT_SPI2_*`。

## 提交规范（commitlint）

仓库用 [commitlint](https://commitlint.js.org/) 约束提交信息，规范为 **Angular / Conventional
Commits**（规则集 `@commitlint/config-conventional`，并要求简述至少含一个汉字）。校验点在 Git 的
`commit-msg` 阶段，由 Vite+ 的 Hook 转发器调用仓库内的 `.vite-hooks/commit-msg`，不合规的提交会被直接拒绝。

### 提交信息格式

```text
<type>(<scope>): <subject>
```

- `type`：`feat` `fix` `docs` `style` `refactor` `perf` `test` `build` `ci` `chore` `revert`
- `scope`：可选，本仓库惯用 `core` / `board` / `scripts` / `docs` / `xpulse` / `deps`
- `subject`：动词开头、至少含一个汉字、不超过 50 字、结尾不加句号或分号；允许 `GPIO` 等英文标识开头
- 破坏性变更写成 `feat(core)!: ...`，或在 footer 加 `BREAKING CHANGE: ...`

```text
feat(core): 点亮 PC2 板载红灯
fix(scripts): 修正 clangd 脚本的路径转义
docs: 补充烧录说明
```

### 首次启用

依赖只用于提交校验，**不参与固件编译**，不装也能正常 `pio run`。

推荐使用 `vp` / `pnpm` 进行 Node 包管理。

1. 安装依赖

```bash
vp install
```

```bash
npm install
```

```bash
pnpm install
```

2. 启用 Hook 转发器

```bash
vp hooks enable
```

```bash
npm run hooks:install
```

```bash
pnpm run hooks:install
```

之后提交时转发器会自动调用已入库的 `.vite-hooks/commit-msg`。

> 仓库提交的是 `pnpm-lock.yaml`；用 npm 会另外生成 `package-lock.json`，两种 lockfile 不要同时提交。

### 手动校验 / 临时跳过

复查上一次提交信息（或任意消息文件）：

```bash
vpx commitlint --edit .git/COMMIT_EDITMSG
```

```bash
npx --no-install commitlint --edit .git/COMMIT_EDITMSG
```

```bash
pnpm exec commitlint --edit .git/COMMIT_EDITMSG
```

> 直接校验一段文本时使用管道输入语法：`echo "feat: xxx" | pnpm exec commitlint`

临时禁用 Git Hook：

```bash
VP_GIT_HOOKS=0 git commit -m "Not Linted: 临时跳过校验"   # HUSKY=0 同样生效
```

```powershell
$env:VP_GIT_HOOKS=0; git commit -m "Not Linted: 临时跳过校验"   # PowerShell 不支持行内赋值
```

> `$env:VP_GIT_HOOKS` 会持续整个 PowerShell 会话，复位用 `Remove-Item Env:VP_GIT_HOOKS`。

### 卸载 commitlint

按顺序操作，否则 Hook 会因找不到 commitlint 让之后每次提交都失败。

1）拆除转发器（unset `core.hooksPath`、删除 `.vite-hooks/_`、记录本地禁用偏好）：

```bash
vp hooks disable
```

```bash
npm run hooks:uninstall
```

```bash
pnpm run hooks:uninstall
```

2）移除依赖：

```bash
vp remove @commitlint/cli @commitlint/config-conventional
```

```bash
npm uninstall @commitlint/cli @commitlint/config-conventional
```

```bash
pnpm remove @commitlint/cli @commitlint/config-conventional
```

3）删除 Hook 脚本与配置：

```bash
git rm -r .vite-hooks commitlint.config.mjs
```

（尚未提交过这些文件时，直接 `rm -rf .vite-hooks commitlint.config.mjs` 即可。）

若不再需要 Node 工具链，再删掉 `package.json`、lockfile、`node_modules/` 以及 `.gitignore` 里的 `node_modules/` 条目。只想在本机停用而不卸载，执行第 1 步即可（`vp hooks status` 查看状态）。

## clangd 初始化

`pio run -t compiledb` 会在项目根目录生成 `compile_commands.json`，clangd 靠它拿到每个
源文件的真实编译参数（含 `arm-none-eabi-gcc` 的 `--sysroot` / `-mcpu` 等），否则 STM32
的 HAL 头文件会大面积报红。

生成后的目录结构：

```text
<project>/
├── compile_commands.json
├── .clangd
├── platformio.ini
├── Core/
├── app/
├── Drivers/
└── ...
```

> `Drivers/` 由 CubeMX 生成，已被 `.gitignore` 忽略；HAL 头文件实际来自 PlatformIO 的
> `framework-stm32cubeg4` 包，`--query-driver` 就是让 clangd 去问本机的
> `arm-none-eabi-gcc` 要这些内置头文件路径。
>
> 仓库自带的 `.vscode/settings.json` 已经预置了 clangd 配置，扩展列表里也推荐了
> `vscode-clangd`，所以正常情况只要跑一次脚本（或下面两条命令）即可。

### 一键脚本（推荐）

Windows PowerShell —— 脚本未做代码签名，需要绕过执行策略，否则会报
`无法加载文件 ... 因为在此系统上禁止运行脚本`：

```powershell
# 方式一：只对这一次进程生效，不改系统设置
powershell -ExecutionPolicy Bypass -File .\scripts\init-clangd.ps1

# 方式二：在当前窗口解除限制后再运行
Set-ExecutionPolicy -Scope Process -ExecutionPolicy Bypass
.\scripts\init-clangd.ps1
```

如果脚本是从别的机器/压缩包拷来的，可能还带 `Zone.Identifier` 标记，先解除锁定：

```powershell
Unblock-File .\scripts\init-clangd.ps1
```

Linux / macOS / Git Bash：

```bash
./scripts/init-clangd.sh
```

也可以用跨平台入口：

```bash
pnpm run clangd
pnpm run clangd:disable
```

`clangd:disable` 会备份并移除 `.vscode/settings.json` 中的 clangd / C_Cpp 配置，删除 `.clangd`，不删除 `compile_commands.json`。

### 手动执行 — Windows PowerShell

```powershell
pio run -t compiledb
@'
CompileFlags:
CompilationDatabase: .
'@ | Set-Content -Encoding utf8 .clangd
New-Item -ItemType Directory -Force .vscode | Out-Null
@'
{
"C_Cpp.intelliSenseEngine": "disabled",
"clangd.arguments": [
"--compile-commands-dir=${workspaceFolder}",
"--query-driver=**/arm-none-eabi-gcc.exe,**/arm-none-eabi-g++.exe",
"--background-index",
"--clang-tidy"
],
"clangd.restartAfterCrash": true
}
'@ | Set-Content -Encoding utf8 .vscode/settings.json
```

### 手动执行 — Linux Bash

```bash
pio run -t compiledb
cat > .clangd <<'EOF'
CompileFlags:
CompilationDatabase: .
EOF
mkdir -p .vscode
cat > .vscode/settings.json <<'EOF'
{
"C_Cpp.intelliSenseEngine": "disabled",
"clangd.arguments": [
"--compile-commands-dir=${workspaceFolder}",
"--query-driver=**/arm-none-eabi-gcc,**/arm-none-eabi-g++",
"--background-index",
"--clang-tidy"
],
"clangd.restartAfterCrash": true
}
EOF
```

完成后在 VS Code 执行 `clangd: Restart language server`（命令面板 `Ctrl+Shift+P`）。

> 手动执行时注意：上面的写法会**整体覆盖** `.vscode/settings.json`，把仓库原有的
> `files.exclude` / `search.exclude` / `files.associations` 冲掉。想保留就只手工追加
> `clangd.*` 这几项，或者直接用 `scripts/` 里的脚本（它在文件已存在时不会覆盖）。

### 什么时候需要重新生成

每当 `platformio.ini`、board、framework、`build_flags`、依赖或源文件集合发生变化时，
`compile_commands.json` 就会过期（表现为 clangd 报头文件找不到、宏对不上），重新执行：

```text
pio run -t compiledb
```

`compile_commands.json` 和 `.clangd` 都是生成物，已在 `.gitignore` 中忽略，不必提交。

## 故障排查

- **`pio` 命令不存在**：安装 PlatformIO IDE 扩展后重启 VS Code，或 `pip install platformio`。
  用 `pio --version` 核对；Windows 集成终端的 PATH 可能先匹配到旧的 pio shim。
- **WSL2 里 `pio run -t upload` 报 `Error: open failed`**：WSL2 没有 USB 直通，
  OpenOCD 看不到 ST-Link。用 `usbipd-win` 把 ST-Link attach 进 WSL，或改用
  `pnpm flash` / `pnpm flash:only`（WSL 构建，Windows 原生 OpenOCD 烧录）。
  Remote - WSL 不会把 USB 交给 Windows 侧，PlatformIO 仍运行在 Linux 里。
- **找不到下载器 / 探针连不上**：默认走 ST-Link（`upload_protocol = stlink`、
  `debug_tool = stlink`），底层是 PlatformIO 自带的 OpenOCD + `interface/stlink.cfg`。
  换 CMSIS-DAP 时两项一起改成 `cmsis-dap`；仓库刻意不入库 `launch.json`
  （已在 `.gitignore` 忽略），需要 Cortex-Debug 的 launch / attach 配置时按
  [Cortex-Debug 调试示例](docs/DEBUG-CORTEX.md) 自建，并复用
  `scripts/openocd-stlink.cfg` / `scripts/openocd-cmsis-dap.cfg` 两份探针配置。
- **SWD 连接失败（`cannot read IDR` / `No ACK`）**：先查 SWDIO(PA13) / SWCLK(PA14)
  是否接反、GND 是否共地、目标板是否独立供电；必要时降低 `debug_speed`
  或改用「连接时复位」（`connect_assert_srst`）。
- **重复定义符号**：检查是否把 `Drivers/` 加进编译，或删掉了 `platformio.ini` 里
  `build_src_filter = +<*> -<system_stm32g4xx.c>` 的排除规则。
- **链接脚本不对 / Flash 溢出**：确认 `boards/genericSTM32G474VE.json` 的 `mcu`
  是 `stm32g474vet6`，`maximum_size` / `maximum_ram_size` 为 524288 / 131072。
- **生成后外设没生效**：CubeMX 对 `.ioc` 的错误是**非致命**的，信号名写错只会留一行
  `Cannot map signal` 然后静默丢弃外设。核验生成日志无 `Cannot map`、
  `main.c` 有对应 `MX_xxx_Init()`，且手写参数已进 `IPParameters` / `GPIOParameters`
  白名单。见 [CubeMX 工具实测](docs/TOOLING-cubemx.md)。
- **CubeMX 无头生成卡住**：多半是 `.ioc` 的 `ProjectManager.AskForMigrate=true`
  弹了模态迁移框；本仓 `.ioc` 已设为 `false`，若被 CubeMX 生成 / 保存写回 `true`，
  再改回 `false` 即可。见 [占位符清单](docs/PLACEHOLDERS.md) D7。
- **clangd 大面积报红**：`compile_commands.json` 过期或缺失，重跑 `pio run -t compiledb`；
  改过 `platformio.ini`、`build_flags`、board 或源文件集合后都要重跑。
- **提交被拒绝**：提交信息不符合 Conventional Commits 格式，按上面的「提交规范」改写；
  也可用 `pnpm exec commitlint --edit .git/COMMIT_EDITMSG` 复查。

## 工程规约与验证

规约地基见 [工程规约](AGENTS.md)（12 条硬约束、L0–L5 验证关卡、与 commitlint 的分工），
复制模板后必查项见 [占位符清单](docs/PLACEHOLDERS.md)，工具实测结论见
[CubeMX 工具实测](docs/TOOLING-cubemx.md)，调试配置见
[Cortex-Debug 调试示例](docs/DEBUG-CORTEX.md)，模块边界见 [架构说明](docs/architecture.md)，
上位机运行说明见 [host/README.md](host/README.md)，尚未完成的 L5 实板项见
[硬件实测缺项](docs/HARDWARE-TESTS.md)。

- **版本锁定**：PlatformIO Core 6.2.0、`ststm32@20.1.0`、`framework-stm32cubeg4@1.6.3`、
  `toolchain-gccarmnoneeabi@1.70201.0`、`tool-ldscripts-ststm32@0.3.0`、
  `tool-openocd@3.1200.7`。CubeG4 1.6.3 与本机 CubeMX 的 FW_G4 V1.6.3 同版本；
  升级须同步验证「生成代码 + 构建」，不要单独升 HAL。ststm32 20.1.0 只接受
  toolchain `<1.80000.0`，所以最新的 1.140201.0 不能直接替换 1.70201.0。
- **编译选项**：工程源码用 C11 + `-Wall -Wextra -Werror`（`build_src_flags`），
  严格选项不施加于 HAL/CMSIS；`-Werror` 一旦开启，新增告警会直接让构建失败。
- **链接期可见性**（`build_flags`）：`-fdata-sections` / `-ffunction-sections`
  配合 `-Wl,--gc-sections` 去掉未用段；`-Wl,--print-memory-usage` 让每次链接
  直接打印 Flash / RAM 占用；`-Wl,-Map=${BUILD_DIR}/firmware.map` 产出
  `.pio/build/genericSTM32G474VE/firmware.map`，便于查段与符号布局。
- **浮点 printf**：newlib-nano 默认不含 `%f`，需要时在 `platformio.ini` 加
  `-Wl,-u,_printf_float` 并重新构建（会增加 Flash/RAM 占用）。
- **验证关卡**：L0 未验证 / L1 静态 / L2 主机回归（主机 GCC 编译不依赖 HAL 的纯 C，
  不需要开发板）/ L3 `pio run` / L4 CubeMX 生成核验（任何 `.ioc` 改动必做）/
  L5 实板。提交信息里如实写明做到的等级，纯文档改动明确写「未运行构建」。
- **构建通过不等于能用**：影响运行时行为的改动必须实板确认，结论里区分
  「编译通过」与「实板验证过」，不要复用旧构建数字充当本次证据。
