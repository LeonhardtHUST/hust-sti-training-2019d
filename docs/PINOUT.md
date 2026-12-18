# 引脚与接线总表

本文把 STM32G474VET6（XPulse / Penguins-G474，LQFP100）在本工程里用到的引脚、
板上网络、`.ioc` 配置和排针位置集中到一张表，便于接线、查错和评审。

三处信息的分工，改硬件时必须同时核对：

| 位置 | 管什么 | 谁维护 |
| --- | --- | --- |
| `template-mcu-minimal-STM32G474VET6-XPulse.ioc` | 引脚模式 / 复用功能 / 上下拉 / 时钟 / 外设 | 人 + CubeMX，**唯一事实源** |
| `Core/Inc/xpulse.h` | 「信号 → 引脚」的 C 宏，业务代码只引用它 | 人，CubeMX 不生成 |
| 本文 | 一张表查全：LQFP100 脚号、网络名、当前配置、排针位置 | 人 |

> 判定规则：**`.ioc` 没配的外设，即使板上有网络也不能直接用。** 下表把
> 「已由 `.ioc` 配置」和「板上已引出、当前未配置」分开写，避免把原理图网络
> 当成可用外设。

## 1. 当前 `.ioc` 已配置的引脚

按功能分组。`初始电平` 是 CubeMX 生成的 `HAL_GPIO_WritePin()` 初值。

### 1.1 指示灯与按键

| MCU 引脚 | LQFP100 | 板级网络 | `.ioc` 配置 | 初始电平 | 说明 |
| --- | --- | --- | --- | --- | --- |
| PC0 | 15 | `LED_B` | GPIO_Output | 高 | 蓝灯，共阳 **低电平点亮** |
| PC1 | 16 | `LED_G` | GPIO_Output | 高 | 绿灯，共阳 **低电平点亮** |
| PC2 | 17 | `LED_R` | GPIO_Output | 高 | 红灯，共阳 **低电平点亮** |
| PB8 | 95 | `KEY1` / `BOOT0` | GPIO_Input | — | 板载 10 kΩ 下拉，**按下为高**；生成代码为 `GPIO_NOPULL` |

> PB8 就是 BOOT0。上电瞬间按住 KEY1 会进入系统 Bootloader；上电后再按才是
> 普通用户键。KEY2 是硬件复位键，直接拉 NRST，不经过 GPIO。

### 1.2 调试与 USB

| MCU 引脚 | LQFP100 | 板级网络 | `.ioc` 配置 | 说明 |
| --- | --- | --- | --- | --- |
| PA13 | 76 | `SWDIO` | SYS_JTMS-SWDIO | 接 P1-4 |
| PA14 | 77 | `SWCLK` | SYS_JTCK-SWCLK | 接 P1-2 |
| PA11 | 72 | `USB_DM` | USB_Device | USB-C，全速从机 |
| PA12 | 73 | `USB_DP` | USB_Device | USB-C，全速从机 |

### 1.3 ADC 测量通道

| MCU 引脚 | LQFP100 | 板级网络 | `.ioc` 配置 | 说明 |
| --- | --- | --- | --- | --- |
| PA0 | 20 | `EXT_ADC_CH1` | ADC1_IN1，单端 | 前端 CH1，DUT 输入 |
| PA1 | 21 | `EXT_ADC_CH2` | ADC1_IN2，单端 | 后端 CH2，DUT 输出 |

ADC1 规则组按 `CH1 → CH2` 顺序转换，由 TIM6 TRGO 触发，DMA1 搬运。
采样率与点数见 `Core/Inc/acquisition.h`。

### 1.4 1.8 寸 TFT（SPI2 + 4 根 GPIO）

| MCU 引脚 | LQFP100 | 板级网络 | `.ioc` 配置 | 初始电平 | LCD 8 pin 丝印 |
| --- | --- | --- | --- | --- | --- |
| PB13 | 52 | `EXT_SPI2_SCK` | SPI2_SCK，上拉 | — | `SCL` |
| PB15 | 54 | `EXT_SPI2_MOSI` | SPI2_MOSI，上拉 | — | `SDA` |
| PA5 | 27 | `EXT_SPI1_SCK` | GPIO_Output | 高 | `RES`，低有效 |
| PA6 | 28 | `EXT_SPI1_MISO` | GPIO_Output | 低 | `BL`，高 = 背光点亮 |
| PA7 | 29 | `EXT_SPI1_MOSI` | GPIO_Output | 高 | `CS`，低有效 |
| PB14 | 53 | `EXT_SPI2_MISO` | GPIO_Output | 低 | `DC`，高 = 数据 |

> 这四根控制脚在原理图上的网络名属于 SPI1 / SPI2_MISO，但本工程把它们当
> 普通 GPIO 用，**不要**在 CubeMX 里再给 SPI1 开复用，否则会和 LCD 抢脚。
> SPI2 只开单线主机发送（`SPI_DIRECTION_1LINE`），模式 0、约 5.3125 MBit/s。
>
> LCD 供电：GND 接 P2-1，VCC 优先接 P3 的 5V（pin 41/43）；只有确认模块是
> 裸 3.3 V 直供时才接 P2-2 的 3V3。详细飞线见 [LCD 接线](LCD-WIRING.md)。

### 1.5 AD9959 与三板控制（P3）

| MCU 引脚 | LQFP100 | 板级网络 | `.ioc` 配置 | 初始电平 | 方向 / 有效电平 |
| --- | --- | --- | --- | --- | --- |
| PD0 | 82 | `AD9959_SDIO0` | GPIO_Output | 低 | 主机 → AD9959 数据（2-wire） |
| PD1 | 83 | `AD9959_SCLK` | GPIO_Output | 低 | 串行时钟 |
| PD2 | 84 | `AD9959_CS` | GPIO_Output | 高 | **低有效**片选 |
| PD3 | 85 | `AD9959_UPDATE` | GPIO_Output | 低 | **高有效** I/O_UPDATE |
| PD4 | 86 | `AD9959_RESET` | GPIO_Output | 低 | **高有效**复位 |
| PD5 | 87 | `FE_CTRL` | GPIO_Output | 低 | 高 = PhotoMOS 闭合，旁路前端 10 kΩ |
| PD6 | 88 | `BE_CTRL` | GPIO_Output | 低 | 高 = PhotoMOS 闭合，接入后端 1 kΩ |
| PD7 | 89 | 备用 | 未配置 | — | 原理图引到 P3-21，当前不用 |

> `FE_CTRL` / `BE_CTRL` 的 `初始电平` 只是 `MX_GPIO_Init()` 的瞬时值。
> `board_control_init()` 随后把稳定默认态定为 **FE_CTRL = 高（旁路 10 kΩ）、
> BE_CTRL = 低（1 kΩ 断开）**，见 `app/src/board_control.c`。

AD9959 模块 P2 与 XPulse P3 的逐脚对应、三板模拟网表默认值见
[AD9959 与三板测量接线](HARDWARE-WIRING.md)。

### 1.6 时钟与复位

| MCU 引脚 | LQFP100 | 板级网络 | `.ioc` 配置 | 说明 |
| --- | --- | --- | --- | --- |
| PF0 | 12 | `OSC_IN_H` | RCC_OSC_IN | 8 MHz HSE 晶振 |
| PF1 | 13 | `OSC_OUT_H` | RCC_OSC_OUT | 8 MHz HSE 晶振 |
| PG10 | 14 | `NRST` | 专用复位脚 | 不能当普通 GPIO；板载 KEY2 |
| PC14 | 8 | `OSC_IN_L` | 未配置 | 32.768 kHz LSE 预留 |
| PC15 | 9 | `OSC_OUT_L` | 未配置 | 32.768 kHz LSE 预留 |

当前时钟：HSE 8 MHz → PLL（M=2、N=85、R=2）→ **170 MHz** SYSCLK；
USB 时钟取 HSI48。

## 2. 板上有网络、当前 `.ioc` 未配置的引脚

这些网络引到了 FPC1 / P2 / P3，但本工程没有启用对应外设。**要用时先在
CubeMX 里配置，再重新生成**，不要直接在代码里写 `GPIO_PIN_x`。

| MCU 引脚 | LQFP100 | 板级网络 | 可用外设 | 位置 |
| --- | --- | --- | --- | --- |
| PA9 | 70 | `TX` | USART1_TX | P1-1 |
| PA10 | 71 | `RX` | USART1_RX | P1-3 |
| PC10 | 79 | `EXT_TX` | USART3_TX | FPC1-3 |
| PC11 | 80 | `EXT_RX` | USART3_RX | FPC1-4 |
| PC8 | 67 | `EXT_I2C_SCL` | I2C3_SCL | FPC1-10 |
| PC9 | 68 | `EXT_I2C_SDA` | I2C3_SDA | FPC1-9 |
| PE10 | 41 | `QSPI_CLK` | QUADSPI_CLK | 板载 W25Q32 |
| PE11 | 42 | `QSPI_NCS` | QUADSPI_NCS | 板载 W25Q32 |
| PE12 | 43 | `QSPI_IO0` | QUADSPI_IO0 | 板载 W25Q32 |
| PE13 | 44 | `QSPI_IO1` | QUADSPI_IO1 | 板载 W25Q32 |
| PE14 | 45 | `QSPI_IO2` | QUADSPI_IO2 | 板载 W25Q32 |
| PE15 | 46 | `QSPI_IO3` | QUADSPI_IO3 | 板载 W25Q32 |

> 固件日志和上位机走的是 **USB CDC**，不是 USART1；USART1 只是板上引出的
> 调试串口网络。QSPI Flash 当前也没有挂载文件系统。

## 3. 排针与 FPC 位置

### 3.1 P1（2×4 调试排针）

| P1 脚 | 信号 | MCU |
| --- | --- | --- |
| 1 | `TX` | PA9 / USART1_TX（未配置） |
| 2 | `SWCLK` | PA14 |
| 3 | `RX` | PA10 / USART1_RX（未配置） |
| 4 | `SWDIO` | PA13 |
| 5 | `NRST` | PG10 |
| 6 | `GND` | — |
| 7 | `3V3` | — |
| 8 | `5V` | — |

### 3.2 P2（2×22 IO 排针，本工程用到的脚）

| P2 脚 | 信号 | MCU | 用途 |
| --- | --- | --- | --- |
| 1 | `GND` | — | LCD / 外部模块地 |
| 2 | `3V3` | — | 仅裸 3.3 V 模块 |
| 7 | `EXT_ADC_CH1` | PA0 | 前端调理输出（测 DUT 输入） |
| 10 | `EXT_ADC_CH2` | PA1 | 后端调理输出（测 DUT 输出） |
| 13 | `EXT_SPI1_MISO` | PA6 | LCD `BL` |
| 14 | `EXT_SPI1_SCK` | PA5 | LCD `RES` |
| 16 | `EXT_SPI1_MOSI` | PA7 | LCD `CS` |
| 35 | `EXT_SPI2_SCK` | PB13 | LCD `SCL` |
| 36 | `EXT_SPI2_MISO` | PB14 | LCD `DC` |
| 37 | `EXT_SPI2_MOSI` | PB15 | LCD `SDA` |

> P2 的 1 脚在 GND / 3V3 端（1 = GND，2 = 3V3）；P3 的 1 脚是 3V3、2 脚是
> GND，两个排针方向相反，接线前先用万用表确认。

### 3.3 P3（2×22 IO 排针，AD9959 / 三板）

| P3 脚 | 信号 | MCU | 用途 |
| --- | --- | --- | --- |
| 2 | `GND` | — | 模块 / 三板公共地 |
| 21 | `PD7` | PD7 | 备用，未配置 |
| 22 | `BE_CTRL` | PD6 | 后端 1 kΩ 负载切换 |
| 23 | `AD9959_RESET` | PD4 | AD9959 复位 |
| 24 | `FE_CTRL` | PD5 | 前端 10 kΩ 切换 |
| 25 | `AD9959_CS` | PD2 | AD9959 片选 |
| 26 | `AD9959_UPDATE` | PD3 | AD9959 I/O_UPDATE |
| 27 | `AD9959_SDIO0` | PD0 | AD9959 数据 |
| 28 | `AD9959_SCLK` | PD1 | AD9959 时钟 |
| 41 / 43 | `5V` | — | AD9959 模块 J1、LCD VCC |

### 3.4 FPC1（18 pin，0.5 mm）

| FPC1 脚 | 网络 | MCU | 备注 |
| --- | --- | --- | --- |
| 1 | `NRST` | PG10 | 复位 |
| 2 | `BOOT` | PB8 | BOOT0 / KEY1 |
| 3 | `EXT_TX` | PC10 | USART3_TX（未配置） |
| 4 | `EXT_RX` | PC11 | USART3_RX（未配置） |
| 5 | `3V3` | — | 电源 |
| 6 | `GND` | — | 地 |
| 7 | `EXT_ADC_CH1` | PA0 | ADC1_IN1 |
| 8 | `EXT_ADC_CH2` | PA1 | ADC1_IN2 |
| 9 | `EXT_I2C_SDA` | PC9 | I2C3_SDA（未配置） |
| 10 | `EXT_I2C_SCL` | PC8 | I2C3_SCL（未配置） |
| 11 | `EXT_SPI1_MOSI` | PA7 | 当前作 LCD `CS` |
| 12 | `EXT_SPI1_MISO` | PA6 | 当前作 LCD `BL` |
| 13 | `EXT_SPI1_SCK` | PA5 | 当前作 LCD `RES` |
| 14 | `EXT_SPI2_MOSI` | PB15 | LCD `SDA` |
| 15 | `EXT_SPI2_MISO` | PB14 | LCD `DC` |
| 16 | `EXT_SPI2_SCK` | PB13 | LCD `SCL` |
| 17 / 18 | `GND`（壳体） | — | 固定脚 |

> 用 2.54 飞线接 1.8 寸屏时，不要再插原来的 FPC 屏，避免两路并接。

## 4. LCD 模块 8 pin 对照

适用丝印：`GND VCC SCL SDA RES DC CS BL`。

| LCD 引脚 | 接到 | 板端位置 | 说明 |
| --- | --- | --- | --- |
| `GND` | GND | P2-1 | 地 |
| `VCC` | 5V | P3-41 / 43 | 模块带稳压时优先 5 V |
| `SCL` | PB13 / SPI2_SCK | P2-35 | SPI 时钟，mode 0 |
| `SDA` | PB15 / SPI2_MOSI | P2-37 | 只发不收 |
| `RES` | PA5 | P2-14 | 低有效复位 |
| `DC` | PB14 | P2-36 | 高 = 数据，低 = 命令 |
| `CS` | PA7 | P2-16 | 低有效片选 |
| `BL` | PA6 | P2-13 | 高 = 背光点亮 |

详细供电、反色、偏移和排错见 [LCD 2.54 飞线接线](LCD-WIRING.md)。

## 5. AD9959 模块 P2 控制口

单频点、2-wire 模式，模块 J1 由 5V 供电（最大约 400 mA）。

| AD9959 P2 脚 | 信号 | 接到 |
| --- | --- | --- |
| 1 / 3 / 5 / 7 | P0 / P1 / P2 / P3 | GND |
| 2 | GND | GND |
| 4 | PDC | GND（正常工作） |
| 6 | `REST` | XPulse PD4 |
| 8 | `I/O_UPDATE` | XPulse PD3 |
| 9 | `SDIO0` | XPulse PD0 |
| 10 | `CS` | XPulse PD2 |
| 11 / 13 / 14 | SDIO1 / SDIO2 / SDIO3 | GND |
| 12 | `SCLK` | XPulse PD1 |

模块板载 25 MHz 晶振，PLL ×20 → 500 MSPS；CH0（J2 SMA）和 CH1 同步输出，任选一路接三板前端 RF1。
完整说明见 [AD9959 与三板测量接线](HARDWARE-WIRING.md)。

## 6. 有效电平速查

| 信号 | 有效电平 | 说明 |
| --- | --- | --- |
| `LED_B/G/R` | 低 | 共阳接 3V3，写 `RESET` 点亮 |
| `KEY1` | 高 | 板载 10 kΩ 下拉 |
| LCD `RES` / `CS` | 低 | 复位 / 片选 |
| LCD `DC` | 高 = 数据 | 低 = 命令 |
| LCD `BL` | 高 | 背光点亮 |
| `AD9959_CS` | 低 | 片选 |
| `AD9959_UPDATE` / `RESET` | 高 | 更新 / 复位 |
| `FE_CTRL` | 高 = PhotoMOS 闭合 | 旁路前端 10 kΩ |
| `BE_CTRL` | 高 = PhotoMOS 闭合 | 接入后端 1 kΩ |
| 串口 | 115200 8N1 | USART1 预留；固件日志走 USB CDC |

## 7. 改引脚时的检查清单

1. 先在 `.ioc` 里改引脚 / 外设，再 `project generate`；不要在生成文件里手改。
2. 按 [工程规约](../AGENTS.md) §2.3 做 L4 核验：生成日志无 `Cannot map`，
   `Core/Src/main.c` 里有对应的 `MX_xxx_Init()`。
3. 同步更新 `Core/Inc/xpulse.h` 的「信号 → 引脚」宏；业务代码只引用宏，
   不要散落 `GPIO_PIN_x` / `GPIOx`。
4. 同步更新本文和相关的 [LCD 接线](LCD-WIRING.md) /
   [AD9959 与三板测量接线](HARDWARE-WIRING.md)。
5. 跑 `pio run`（L3）；影响运行时行为的改动还要上板确认（L5）。
