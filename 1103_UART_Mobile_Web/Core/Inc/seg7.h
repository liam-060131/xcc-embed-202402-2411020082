/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    seg7.h
  * @brief   6-digit common-anode LED display connected to FSMC Bank1.Sector3.
  ******************************************************************************
  */
/* USER CODE END Header */

#ifndef __SEG7_H__
#define __SEG7_H__

#include "main.h"

void SEG7_Init(void);
void SEG7_Scan(void);
void SEG7_SetTime(uint8_t hour, uint8_t minute, uint8_t second);

#endif /* __SEG7_H__ */
