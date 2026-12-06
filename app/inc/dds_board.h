/**
 * @file    dds_board.h
 * @brief   AD9959 板级绑定入口。
 *
 * @note    串行口使用 GPIO 位翻转：PD0=SDIO0、PD1=SCLK、PD2=CS、
 *          PD3=I/O_UPDATE、PD4=RESET；PD5/PD6 是 FE/BE PhotoMOS 控制。
 *          引脚定义见 Core/Inc/xpulse.h 第 9 节。删除 platformio.ini 的
 *          -DXPULSE_DDS_ENABLED 可退回未启用分支。
 */

#ifndef DDS_BOARD_H
#define DDS_BOARD_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 初始化板级总线并调用 dds_init()。
 * @retval true  AD9959 已就绪
 * @retval false 未启用板级绑定，或总线初始化失败
 */
bool dds_board_init(void);

/** @brief 查询 AD9959 是否已就绪。 */
bool dds_board_is_ready(void);

#ifdef __cplusplus
}
#endif

#endif /* DDS_BOARD_H */
