/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.h
  * @brief          : Header for main.c file.
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef __MAIN_H
#define __MAIN_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "stm32g4xx_hal.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
/* 板级引脚映射（XPulse 专用）。本文件不会被 CubeMX 生成/覆盖，
 * 放在 USER CODE 块里引入，重新生成代码后这行依然保留。 */
#include "xpulse.h"
/* USER CODE END Includes */

/* Exported types ------------------------------------------------------------*/
/* USER CODE BEGIN ET */

/* USER CODE END ET */

/* Exported constants --------------------------------------------------------*/
/* USER CODE BEGIN EC */

/* USER CODE END EC */

/* Exported macro ------------------------------------------------------------*/
/* USER CODE BEGIN EM */

/* USER CODE END EM */

/* Exported functions prototypes ---------------------------------------------*/
void Error_Handler(void);

/* USER CODE BEGIN EFP */

/* USER CODE END EFP */

/* Private defines -----------------------------------------------------------*/
#define LED_B_Pin GPIO_PIN_0
#define LED_B_GPIO_Port GPIOC
#define LED_G_Pin GPIO_PIN_1
#define LED_G_GPIO_Port GPIOC
#define LED_R_Pin GPIO_PIN_2
#define LED_R_GPIO_Port GPIOC
#define AD9959_SDIO0_Pin GPIO_PIN_0
#define AD9959_SDIO0_GPIO_Port GPIOD
#define AD9959_SCLK_Pin GPIO_PIN_1
#define AD9959_SCLK_GPIO_Port GPIOD
#define AD9959_CS_Pin GPIO_PIN_2
#define AD9959_CS_GPIO_Port GPIOD
#define AD9959_UPDATE_Pin GPIO_PIN_3
#define AD9959_UPDATE_GPIO_Port GPIOD
#define AD9959_RESET_Pin GPIO_PIN_4
#define AD9959_RESET_GPIO_Port GPIOD
#define FE_CTRL_Pin GPIO_PIN_5
#define FE_CTRL_GPIO_Port GPIOD
#define BE_CTRL_Pin GPIO_PIN_6
#define BE_CTRL_GPIO_Port GPIOD
#define KEY1_Pin GPIO_PIN_8
#define KEY1_GPIO_Port GPIOB

/* USER CODE BEGIN Private defines */
/* 逻辑电平别名。写在 USER CODE 块内，重新生成时才不会被 CubeMX 抹掉。 */
#define GPIO_LOW        GPIO_PIN_RESET
#define GPIO_HIGH       GPIO_PIN_SET
/* USER CODE END Private defines */

#ifdef __cplusplus
}
#endif

#endif /* __MAIN_H */
