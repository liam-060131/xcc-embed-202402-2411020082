/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    tim.h
  * @brief   TIM6: 1 Hz software clock tick (PSC=8399, ARR=9999).
  *          TIM7: 1 kHz update interrupt for 6-digit 7-segment scanning.
  *
  *          Microsecond timing for DHT11 is provided by the Cortex-M4 DWT
  *          cycle counter (168 MHz). The legacy TIM6_* function names are
  *          kept so the chapter-17 DHT11 driver needs no behavioural change.
  ******************************************************************************
  */
/* USER CODE END Header */

#ifndef __TIM_H__
#define __TIM_H__

#ifdef __cplusplus
extern "C" {
#endif

#include "main.h"

extern TIM_HandleTypeDef htim6;
extern TIM_HandleTypeDef htim7;

void MX_TIM6_Init(void);
void MX_TIM7_Init(void);

/* Microsecond helpers backed by DWT->CYCCNT (wrap-safe, 32 bit). */
void TIM6_Delay_us(uint32_t us);
uint16_t TIM6_Now_us(void);

#ifdef __cplusplus
}
#endif

#endif /* __TIM_H__ */
