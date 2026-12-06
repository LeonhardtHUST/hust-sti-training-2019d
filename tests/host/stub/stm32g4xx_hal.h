/* Host-render stub: only the types/macros used by lcd_port.h. */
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
#endif
