/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    app.h
  * @brief   1103_UART_Mobile_Web business layer:
  *          USART1 text protocol (ENV / ERR / ACK / TIME) and sample cache.
  *
  *          Protocol summary (all lines end with \r\n):
  *            MCU -> PC  ENV,<ti>,<td>,<hi>,<hd>,<seq>,<unix_or_tick>\n
  *            MCU -> PC  ERR,<code>,<seq>\n
  *            MCU -> PC  ACK,OK\n | ACK,REJECT\n
  *            PC  -> MCU TIME,<y>,<m>,<d>,<w>,<h>,<mi>,<s>\n
  *            PC  -> MCU 0xFF (one byte) = resynchronise RX frame boundary
  *
  *          Why not the old binary ACK any more:
  *          The previous lab replied with one raw counter byte per received
  *          byte. It had no message type, no result semantic and no framing,
  *          so a host could not tell "byte received" from "time accepted".
  *          A PC that reconnects mid-frame also has no way to realign.
  *          Text ACK carries an explicit result and 0xFF gives the host a
  *          deterministic way to reset the 7-byte downlink boundary.
  ******************************************************************************
  */
/* USER CODE END Header */

#ifndef __APP_H__
#define __APP_H__

#include "main.h"

#ifdef __cplusplus
extern "C" {
#endif

#define APP_LINE_MAX      96U
#define APP_RX_FRAME_LEN  7U
#define APP_SYNC_BYTE     0xFFU

/* Clock visible to LCD / 7-seg / protocol. */
typedef struct
{
  uint16_t year;
  uint8_t month;
  uint8_t day;
  uint8_t week;
  uint8_t hour;
  uint8_t minute;
  uint8_t second;
} App_Clock_t;

void APP_Init(void);
void APP_Process(void);                 /* called once per main-loop iteration */
void APP_OnUartByte(uint8_t byte);       /* called from HAL_UART_RxCpltCallback */
void APP_OnTick1Hz(void);                /* called from TIM6 update callback */
void APP_AdjustTime(uint8_t field);      /* field: 1=hour, 2=minute, 3=second */

App_Clock_t APP_GetClock(void);

#ifdef __cplusplus
}
#endif

#endif /* __APP_H__ */
