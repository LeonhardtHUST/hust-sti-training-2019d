/**
 * @file    dds_board.h
 * @brief   AD9959 板级绑定入口。
 *
 * @note    具体 SPI / CS / RESET / IO_UPDATE 引脚取决于实际硬件接线。
 *          在引脚表确认前，默认构建不定义 XPULSE_DDS_ENABLED，本模块返回
 *          未就绪；main 会显示 DDS 不可用，而不会去猜引脚。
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
