/**
 * @file    dds_board_config.h
 * @brief   AD9959 板级引脚与时钟配置（XPulse P3 已确认接线）。
 *
 * 串行口用 GPIO 位翻转，不占用 SPI 外设：PD0 = SDIO0（主机 MOSI）、
 * PD1 = SCLK、PD2 = CS、PD3 = I/O_UPDATE、PD4 = REST；PD5/PD6 是
 * 三板前端 10 kΩ 串联 / 后端 1 kΩ 负载的 PhotoMOS 控制。信号 → 引脚
 * 的权威定义在 Core/Inc/xpulse.h 第 9 节，这里只给 dds_board 用的别名。
 *
 * 模块板载 25 MHz 晶振，片内 PLL ×20 得到 500 MSPS；CH0 / CH1 同步输出，任一路可接三板前端 RF1。
 */

#ifndef DDS_BOARD_CONFIG_H
#define DDS_BOARD_CONFIG_H

#define DDS_BOARD_SDIO0_GPIO_Port     GPIOD
#define DDS_BOARD_SDIO0_Pin           GPIO_PIN_0
#define DDS_BOARD_SCLK_GPIO_Port      GPIOD
#define DDS_BOARD_SCLK_Pin            GPIO_PIN_1
#define DDS_BOARD_CS_GPIO_Port        GPIOD
#define DDS_BOARD_CS_Pin              GPIO_PIN_2
#define DDS_BOARD_IO_UPDATE_GPIO_Port GPIOD
#define DDS_BOARD_IO_UPDATE_Pin       GPIO_PIN_3
#define DDS_BOARD_RESET_GPIO_Port     GPIOD
#define DDS_BOARD_RESET_Pin           GPIO_PIN_4

#define DDS_BOARD_REF_CLK_HZ          25000000u
#define DDS_BOARD_SYSCLK_HZ           500000000u
#define DDS_BOARD_CHANNEL_MASK        0x03u

#endif /* DDS_BOARD_CONFIG_H */
