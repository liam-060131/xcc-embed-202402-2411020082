/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    dht11.h
  * @brief   DHT11 on PC13. Chapter-17 style one-wire driver with 40-bit checksum.
  ******************************************************************************
  */
/* USER CODE END Header */

#ifndef __DHT11_H__
#define __DHT11_H__

#include "main.h"

typedef enum
{
  DHT11_ST_WAIT = 0,          /* power-on 2 s wait / next read pending */
  DHT11_ST_OK,                /* last 40-bit frame passed checksum     */
  DHT11_ST_FAIL_CHECKSUM,     /* 40 bits received, checksum wrong     */
  DHT11_ST_FAIL_TIMEOUT,      /* standalone-style communication timeout */
  DHT11_ST_FAIL_DEBUG_PAUSE   /* timeout caused by a debugger CPU halt  */
} DHT11_Status_t;

void DHT11_Init(void);
void DHT11_MaybeRead(void);

DHT11_Status_t DHT11_GetStatus(void);
void DHT11_GetLast(uint8_t *humi_i, uint8_t *humi_d,
                   uint8_t *temp_i, uint8_t *temp_d);
uint32_t DHT11_GetNormalFailCount(void);
uint32_t DHT11_GetDebugPauseCount(void);
/* Increments after every completed read attempt (OK or FAIL). */
uint32_t DHT11_GetSampleId(void);

#endif /* __DHT11_H__ */
