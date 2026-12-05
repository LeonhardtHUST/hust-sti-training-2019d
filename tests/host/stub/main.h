/**
 * @file    main.h
 * @brief   主机回归用的最小 main.h 替身。
 *
 * 编译 measurement.c 时把 tests/host/stub 放在 -I 最前面，避免拉入
 * stm32g4xx_hal.h；测试自己实现 HAL_GetTick()。
 */

#ifndef TEST_MAIN_H
#define TEST_MAIN_H

#include <stdint.h>

uint32_t HAL_GetTick(void);

#endif /* TEST_MAIN_H */
