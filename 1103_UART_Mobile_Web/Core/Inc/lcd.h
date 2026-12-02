/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    lcd.h
  * @brief   ILI9341 320x240 landscape LCD on FSMC Bank1.Sector4.
  ******************************************************************************
  */
/* USER CODE END Header */

#ifndef __LCD_H__
#define __LCD_H__

#include "main.h"

#define LCD_W  320U
#define LCD_H  240U

#define LCD_COLOR_WHITE   0xFFFFU
#define LCD_COLOR_BLUE    0x001FU
#define LCD_COLOR_GREEN   0x07E0U
#define LCD_COLOR_BLACK   0x0000U
#define LCD_COLOR_NAVY    0x0010U

void LCD_Init(void);
void LCD_WriteData(uint16_t data);
void LCD_WriteCmd(uint16_t cmd);
uint16_t LCD_ReadData(void);

void LCD_FillRect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color);
void LCD_Clear(uint16_t color);
void LCD_DrawString(uint16_t x, uint16_t y, const char *str,
                    uint16_t fg, uint16_t bg, uint8_t scale);
void LCD_DrawStringCenter(uint16_t y, const char *str,
                          uint16_t fg, uint16_t bg, uint8_t scale);

#endif /* __LCD_H__ */
