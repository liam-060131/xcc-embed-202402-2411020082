/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    key.h
  * @brief   PE0 / PE1 / PE2 keys: hour / minute / second adjustment.
  ******************************************************************************
  */
/* USER CODE END Header */

#ifndef __KEY_H__
#define __KEY_H__

#include "main.h"

#define KEY_HOUR_PORT   GPIOE
#define KEY_HOUR_PIN    GPIO_PIN_0
#define KEY_MIN_PORT    GPIOE
#define KEY_MIN_PIN     GPIO_PIN_1
#define KEY_SEC_PORT    GPIOE
#define KEY_SEC_PIN     GPIO_PIN_2

void KEY_Init(void);
/* Returns 1 = hour, 2 = minute, 3 = second, 0 = no key. */
uint8_t KEY_Scan(void);

#endif /* __KEY_H__ */
