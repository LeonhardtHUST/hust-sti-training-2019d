/* Host HAL stub for LCD and DDS tests. */
#ifndef TEST_STM32G4XX_HAL_H
#define TEST_STM32G4XX_HAL_H
#include <stdint.h>
typedef struct { int unused; } SPI_HandleTypeDef;
#define GPIOA ((void *)1)
#define GPIOB ((void *)2)
#define GPIO_PIN_5  (1u << 5)
#define GPIO_PIN_6  (1u << 6)
#define GPIO_PIN_7  (1u << 7)
#define GPIO_PIN_14 (1u << 14)
#ifdef XPULSE_DDS_ENABLED
#define GPIOD ((void *)4)
#define GPIO_PIN_0 1u
#define GPIO_PIN_1 2u
#define GPIO_PIN_2 4u
#define GPIO_PIN_3 8u
#define GPIO_PIN_4 16u
#define GPIO_PIN_SET 1u
#define GPIO_PIN_RESET 0u
#define __NOP() ((void)0)
void HAL_GPIO_WritePin(void *port, uint16_t pin, unsigned state);
void HAL_Delay(uint32_t ms);
#endif
#endif
