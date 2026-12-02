/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    key.c
  * @brief   Simple polled keys with software debounce.
  ******************************************************************************
  */
/* USER CODE END Header */

#include "key.h"

void KEY_Init(void)
{
  GPIO_InitTypeDef gpio = {0};

  __HAL_RCC_GPIOE_CLK_ENABLE();

  gpio.Pin = KEY_HOUR_PIN | KEY_MIN_PIN | KEY_SEC_PIN;
  gpio.Mode = GPIO_MODE_INPUT;
  gpio.Pull = GPIO_PULLUP;
  gpio.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOE, &gpio);
}

uint8_t KEY_Scan(void)
{
  if (HAL_GPIO_ReadPin(KEY_HOUR_PORT, KEY_HOUR_PIN) == GPIO_PIN_RESET)
  {
    HAL_Delay(20);
    if (HAL_GPIO_ReadPin(KEY_HOUR_PORT, KEY_HOUR_PIN) == GPIO_PIN_RESET)
    {
      while (HAL_GPIO_ReadPin(KEY_HOUR_PORT, KEY_HOUR_PIN) == GPIO_PIN_RESET)
      {
      }
      return 1;
    }
  }

  if (HAL_GPIO_ReadPin(KEY_MIN_PORT, KEY_MIN_PIN) == GPIO_PIN_RESET)
  {
    HAL_Delay(20);
    if (HAL_GPIO_ReadPin(KEY_MIN_PORT, KEY_MIN_PIN) == GPIO_PIN_RESET)
    {
      while (HAL_GPIO_ReadPin(KEY_MIN_PORT, KEY_MIN_PIN) == GPIO_PIN_RESET)
      {
      }
      return 2;
    }
  }

  if (HAL_GPIO_ReadPin(KEY_SEC_PORT, KEY_SEC_PIN) == GPIO_PIN_RESET)
  {
    HAL_Delay(20);
    if (HAL_GPIO_ReadPin(KEY_SEC_PORT, KEY_SEC_PIN) == GPIO_PIN_RESET)
    {
      while (HAL_GPIO_ReadPin(KEY_SEC_PORT, KEY_SEC_PIN) == GPIO_PIN_RESET)
      {
      }
      return 3;
    }
  }

  return 0;
}
