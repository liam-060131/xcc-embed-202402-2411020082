/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    seg7.c
  * @brief   FSMC Bank1.Sector3 (0x68000000) 6-digit 7-segment display.
  *          D0..D7 = segment code (active low), D8..D13 = digit select (active low).
  *          A dot is added to digit 1 and digit 3 to act as the ':' separators.
  ******************************************************************************
  */
/* USER CODE END Header */

#include "seg7.h"

#define SEG_ADDR  ((volatile uint16_t *)0x68000000U)

/* Common-anode segment codes: 0,1,2,3,4,5,6,7,8,9 (a..g, dp; 0 = lit). */
static const uint8_t seg_code[10] = {
  0xC0, 0xF9, 0xA4, 0xB0, 0x99,
  0x92, 0x82, 0xF8, 0x80, 0x90
};

/* Digit enable codes for DS1..DS6 (0 = selected through PNP driver). */
static const uint8_t dig_code[6] = {
  0xFE, 0xFD, 0xFB, 0xF7, 0xEF, 0xDF
};

static volatile uint8_t seg_digit[6] = {0, 0, 0, 0, 0, 0};
static volatile uint8_t seg_pos = 0;

void SEG7_Init(void)
{
  seg_pos = 0;
  *SEG_ADDR = 0xFFFF;   /* blank all digits */
}

void SEG7_SetTime(uint8_t hour, uint8_t minute, uint8_t second)
{
  uint8_t buf[6];

  buf[0] = hour / 10;
  buf[1] = hour % 10;
  buf[2] = minute / 10;
  buf[3] = minute % 10;
  buf[4] = second / 10;
  buf[5] = second % 10;

  /* Short critical section: the TIM7 ISR also reads seg_digit[]. */
  __disable_irq();
  for (uint8_t i = 0; i < 6; i++)
  {
    seg_digit[i] = buf[i] % 10;
  }
  __enable_irq();
}

/* Called from TIM7 update interrupt every 1 ms. */
void SEG7_Scan(void)
{
  uint8_t value = seg_code[seg_digit[seg_pos]];

  /* Light the dot after hour units (digit 2) and minute units (digit 4). */
  if ((seg_pos == 1) || (seg_pos == 3))
  {
    value &= 0x7F;
  }

  *SEG_ADDR = (uint16_t)(((uint16_t)dig_code[seg_pos] << 8) | value);
  seg_pos++;
  if (seg_pos >= 6)
  {
    seg_pos = 0;
  }
}
