/**
 * @file    board_control.h
 * @brief   三板测量链的 FE_CTRL / BE_CTRL 切换接口。
 *
 * @note    本接口只描述“串联电阻是否插入 / 负载是否接入”的板级语义，
 *          不暴露 HAL 类型，方便上层状态机与主机回归共用。
 *          引脚极性定义在 Core/Inc/xpulse.h 第 9 节：
 *            - FE_CTRL 高 = PhotoMOS 闭合，旁路前端 10 kΩ；
 *            - BE_CTRL 高 = PhotoMOS 闭合，接入后端 1 kΩ 负载。
 */

#ifndef BOARD_CONTROL_H
#define BOARD_CONTROL_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 初始化控制脚状态：前端旁路、后端负载断开。
 * @note  引脚模式由 CubeMX 的 MX_GPIO_Init() 配置；本函数只写默认电平。
 */
void board_control_init(void);

/**
 * @brief 切换前端 10 kΩ 串联电阻。
 * @param[in] inserted true = 串入 10 kΩ（FE_CTRL 低）；
 *                     false = 旁路 10 kΩ（FE_CTRL 高）
 */
void board_control_set_fe_series(bool inserted);

/**
 * @brief 切换后端 1 kΩ 负载。
 * @param[in] connected true = 接入 1 kΩ（BE_CTRL 高）；
 *                      false = 断开负载（BE_CTRL 低）
 */
void board_control_set_be_load(bool connected);

/** @brief 查询前端 10 kΩ 是否处于串入状态。 */
bool board_control_fe_series(void);

/** @brief 查询后端 1 kΩ 负载是否接入。 */
bool board_control_be_load(void);

#ifdef __cplusplus
}
#endif

#endif /* BOARD_CONTROL_H */
