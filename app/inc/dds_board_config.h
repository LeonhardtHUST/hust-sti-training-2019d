/**
 * @file    dds_board_config.h
 * @brief   AD9959 板级引脚与时钟配置（待硬件接线确认后填写）。
 *
 * 默认不定义 XPULSE_DDS_ENABLED，因此下面的宏不会参与编译，固件仍可正常
 * 构建并运行软件四。确认 AD9959 模块接线后：
 *   1. 在 platformio.ini 的 build_flags 里加 -DXPULSE_DDS_ENABLED；
 *   2. 在 .ioc 里配置 SPI 与 CS / RESET / IO_UPDATE 引脚；
 *   3. 取消下面宏的注释并填入实际值；
 *   4. 重新生成代码、构建并做 L4/L5 核验。
 *
 * 示例（数值仅为格式示例，不是本板结论）：
 *   #define DDS_BOARD_SPI             hspi1
 *   #define DDS_BOARD_CS_GPIO_Port    GPIOA
 *   #define DDS_BOARD_CS_Pin          GPIO_PIN_4
 *   #define DDS_BOARD_RESET_GPIO_Port GPIOA
 *   #define DDS_BOARD_RESET_Pin       GPIO_PIN_3
 *   #define DDS_BOARD_IO_UPDATE_GPIO_Port GPIOA
 *   #define DDS_BOARD_IO_UPDATE_Pin   GPIO_PIN_2
 *   #define DDS_BOARD_REF_CLK_HZ      25000000u
 *   #define DDS_BOARD_SYSCLK_HZ       500000000u
 *   #define DDS_BOARD_CHANNEL_MASK    0x01u
 */

#ifndef DDS_BOARD_CONFIG_H
#define DDS_BOARD_CONFIG_H

/* 下面的宏故意留空，由实际硬件接线决定。 */

#endif /* DDS_BOARD_CONFIG_H */
