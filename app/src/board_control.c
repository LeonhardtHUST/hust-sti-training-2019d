/**
 * @file    board_control.c
 * @brief   三板测量链 FE_CTRL / BE_CTRL 的 HAL 实现。
 *
 * 引脚来自 Core/Inc/xpulse.h：
 *   - FE_CTRL 高 = PhotoMOS 闭合，旁路 10 kΩ；低 = 串入 10 kΩ。
 *   - BE_CTRL 高 = PhotoMOS 闭合，接入 1 kΩ；低 = 负载断开。
 *
 * 状态用静态变量镜像，避免为了查询再读 GPIO。board_control_init() 由
 * main 在 MX_GPIO_Init() 之后调用，这里只写电平，不配置引脚模式。
 */

#include <stdbool.h>

#include "board_control.h"
#include "xpulse.h"

static bool s_fe_series;
static bool s_be_load;

void board_control_init(void)
{
    board_control_set_fe_series(false);
    board_control_set_be_load(false);
}

void board_control_set_fe_series(bool inserted)
{
    HAL_GPIO_WritePin(XPULSE_FE_CTRL_GPIO_Port, XPULSE_FE_CTRL_Pin,
                      inserted ? XPULSE_FE_CTRL_OFF : XPULSE_FE_CTRL_ON);
    s_fe_series = inserted;
}

void board_control_set_be_load(bool connected)
{
    HAL_GPIO_WritePin(XPULSE_BE_CTRL_GPIO_Port, XPULSE_BE_CTRL_Pin,
                      connected ? XPULSE_BE_LOAD_ON : XPULSE_BE_LOAD_OFF);
    s_be_load = connected;
}

bool board_control_fe_series(void)
{
    return s_fe_series;
}

bool board_control_be_load(void)
{
    return s_be_load;
}
