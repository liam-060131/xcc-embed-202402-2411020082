/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : 1103_UART_Mobile_Web - STM32F407ZET6 local monitor + serial gateway
  *
  * Local functions (unchanged from previous lab):
  *   LCD   : ILI9341 320x240 landscape on FSMC Bank1.Sector4 (NE4).
  *   TIM7  : 1 kHz interrupt for 6-digit 7-segment dynamic scan (NE3).
  *   Keys  : PE0 hour, PE1 minute, PE2 second.
  *   DHT11 : PC13, 40-bit frame with checksum, >=2 s power-on / inter-frame gap.
  *
  * TIM6  : 1 Hz software clock tick (PSC=8399, ARR=9999).
  * USART1: PA9 TX / PA10 RX, 115200 8N1, no flow control.
  *         Text protocol ENV / ERR / ACK / TIME is implemented in app.c.
  *         0xFF on the downlink resets the 7-byte frame boundary.
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include "usart.h"
#include "gpio.h"
#include "fsmc.h"
#include "tim.h"
#include "lcd.h"
#include "seg7.h"
#include "key.h"
#include "dht11.h"
#include "app.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */

/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
#define UART_BUF_LEN    128U
#define LCD_REFRESH_MS  200U
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
/* USER CODE BEGIN PV */
static uint8_t uart_rx_buf[UART_BUF_LEN];
static volatile uint16_t uart_wr = 0U;
static volatile uint16_t uart_rd = 0U;
static uint8_t uart_one_byte = 0U;
static uint32_t next_lcd_ms = 0U;

/* Last text rendered on each LCD line.  Repainting the whole blue panel at
 * 200 ms costs ~14 ms of FSMC writes and makes the screen visibly flash, so
 * each line is only cleared + redrawn when its own string actually changed. */
#define LCD_LINE_NUM   6U
#define LCD_LINE_LEN   40U
static char lcd_prev[LCD_LINE_NUM][LCD_LINE_LEN];
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
/* USER CODE BEGIN PFP */
static uint8_t UartBufHasData(void);
static uint8_t UartBufRead(void);
static void LCD_DrawStatic(void);
static void LCD_Update(void);
static char *PutUInt(char *p, uint32_t v);
static char *Put2(char *p, uint8_t v);
static char *PutStr(char *p, const char *s);
static uint8_t LCD_CommitLine(uint8_t idx, const char *s);
/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

static const char *const week_name[8] = {
  "", "Monday", "Tuesday", "Wednesday",
  "Thursday", "Friday", "Saturday", "Sunday"
};

static uint8_t UartBufHasData(void)
{
  return (uint8_t)(uart_wr != uart_rd);
}

static uint8_t UartBufRead(void)
{
  uint8_t data = uart_rx_buf[uart_rd];
  uart_rd = (uint16_t)((uart_rd + 1U) % UART_BUF_LEN);
  return data;
}

static char *PutUInt(char *p, uint32_t v)
{
  char tmp[12];
  uint8_t i = 0U;

  if (v == 0U) { tmp[i++] = '0'; }
  while (v != 0U) { tmp[i++] = (char)('0' + (v % 10U)); v /= 10U; }
  while (i != 0U) { *p++ = tmp[--i]; }
  *p = '\0';
  return p;
}

static char *Put2(char *p, uint8_t v)
{
  *p++ = (char)('0' + (v / 10U));
  *p++ = (char)('0' + (v % 10U));
  *p = '\0';
  return p;
}

static char *PutStr(char *p, const char *s)
{
  while (*s != '\0') { *p++ = *s++; }
  *p = '\0';
  return p;
}

/* Returns 1 when the line text differs from what is already on the glass, so
 * the caller knows it has to erase and redraw that band. */
static uint8_t LCD_CommitLine(uint8_t idx, const char *s)
{
  char *dst;
  const char *src;

  if (idx >= LCD_LINE_NUM)
  {
    return 0U;
  }

  dst = lcd_prev[idx];
  src = s;
  while ((*dst != '\0') && (*src != '\0'))
  {
    if (*dst != *src)
    {
      break;
    }
    dst++;
    src++;
  }

  if ((*dst == '\0') && (*src == '\0'))
  {
    return 0U;                 /* identical -> nothing to do */
  }

  dst = lcd_prev[idx];
  src = s;
  while ((*src != '\0') && ((uint16_t)(dst - lcd_prev[idx]) < (LCD_LINE_LEN - 1U)))
  {
    *dst++ = *src++;
  }
  *dst = '\0';
  return 1U;
}

static void LCD_DrawStatic(void)
{
  LCD_Clear(LCD_COLOR_WHITE);
  LCD_FillRect(0, 128, LCD_W, (uint16_t)(LCD_H - 128U), LCD_COLOR_BLUE);
  LCD_DrawString(12, 12, "1103_UART_Mobile_Web / Serial Gateway",
                 LCD_COLOR_NAVY, LCD_COLOR_WHITE, 1U);
}

static void LCD_Update(void)
{
  char text[64];
  char *p;
  App_Clock_t c = APP_GetClock();
  uint8_t hi, hd, ti, td;
  DHT11_Status_t st;
  const char *status_text;

  /* Large time in a green box (upper white half). */
  p = text;
  p = Put2(p, c.hour);
  *p++ = ':';
  p = Put2(p, c.minute);
  *p++ = ':';
  (void)Put2(p, c.second);

  if (LCD_CommitLine(0U, text) != 0U)
  {
    LCD_FillRect(55, 46, 210, 32, LCD_COLOR_GREEN);
    LCD_DrawStringCenter(46, text, LCD_COLOR_BLACK, LCD_COLOR_GREEN, 4U);
  }

  p = text;
  p = PutUInt(p, c.year);
  *p++ = '-';
  p = Put2(p, c.month);
  *p++ = '-';
  p = Put2(p, c.day);
  *p++ = ' ';
  (void)PutStr(p, ((c.week >= 1U) && (c.week <= 7U)) ? week_name[c.week] : "");

  if (LCD_CommitLine(1U, text) != 0U)
  {
    LCD_FillRect(0, 88, LCD_W, 22, LCD_COLOR_WHITE);
    LCD_DrawStringCenter(92, text, LCD_COLOR_NAVY, LCD_COLOR_WHITE, 2U);
  }

  DHT11_GetLast(&hi, &hd, &ti, &td);
  st = DHT11_GetStatus();

  switch (st)
  {
    case DHT11_ST_OK:               status_text = "DHT11: OK"; break;
    case DHT11_ST_FAIL_CHECKSUM:    status_text = "DHT11: FAIL"; break;
    case DHT11_ST_FAIL_TIMEOUT:     status_text = "DHT11: TIMEOUT"; break;
    case DHT11_ST_FAIL_DEBUG_PAUSE: status_text = "DHT11: PAUSE"; break;
    case DHT11_ST_WAIT:
    default:                        status_text = "DHT11: WAIT"; break;
  }

  /* DHT11 byte1 / byte3 hold the decimal DIGIT (0-9), not tenths.  The old
   * "td / 10" always evaluated to 0, so the LCD showed e.g. 24.0 while the
   * web page (which uses td % 10) showed 24.2.  Use % 10 so both agree. */
  p = text;
  p = PutStr(p, "Temp: ");
  p = PutUInt(p, ti);
  *p++ = '.';
  p = PutUInt(p, (uint32_t)(td % 10U));
  (void)PutStr(p, " C");
  if (LCD_CommitLine(2U, text) != 0U)
  {
    LCD_FillRect(0, 132, LCD_W, 20, LCD_COLOR_BLUE);
    LCD_DrawString(16, 134, text, LCD_COLOR_WHITE, LCD_COLOR_BLUE, 2U);
  }

  p = text;
  p = PutStr(p, "Humi: ");
  p = PutUInt(p, hi);
  *p++ = '.';
  p = PutUInt(p, (uint32_t)(hd % 10U));
  (void)PutStr(p, " %RH");
  if (LCD_CommitLine(3U, text) != 0U)
  {
    LCD_FillRect(0, 154, LCD_W, 20, LCD_COLOR_BLUE);
    LCD_DrawString(16, 156, text, LCD_COLOR_WHITE, LCD_COLOR_BLUE, 2U);
  }

  /* Same sample id the PC prints as "seq", so board and web can be
   * cross-checked at a glance instead of by comparing temperature only. */
  p = text;
  p = PutStr(p, "Seq : ");
  (void)PutUInt(p, DHT11_GetSampleId());
  if (LCD_CommitLine(4U, text) != 0U)
  {
    LCD_FillRect(0, 176, LCD_W, 20, LCD_COLOR_BLUE);
    LCD_DrawString(16, 178, text, LCD_COLOR_WHITE, LCD_COLOR_BLUE, 2U);
  }

  if (LCD_CommitLine(5U, status_text) != 0U)
  {
    LCD_FillRect(0, 198, LCD_W, 20, LCD_COLOR_BLUE);
    LCD_DrawString(16, 200, status_text, LCD_COLOR_WHITE, LCD_COLOR_BLUE, 2U);
  }

  SEG7_SetTime(c.hour, c.minute, c.second);
}

/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{
  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  MX_GPIO_Init();
  MX_USART1_UART_Init();
  MX_FSMC_Init();
  MX_TIM6_Init();
  MX_TIM7_Init();

  /* USER CODE BEGIN 2 */
  LCD_Init();
  LCD_DrawStatic();
  SEG7_Init();
  KEY_Init();
  DHT11_Init();
  APP_Init();

  HAL_TIM_Base_Start_IT(&htim6);     /* TIM6: 1 Hz software clock */
  HAL_TIM_Base_Start_IT(&htim7);     /* TIM7: 1 ms digit scan    */
  HAL_UART_Receive_IT(&huart1, &uart_one_byte, 1);
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
    while (UartBufHasData())
    {
      APP_OnUartByte(UartBufRead());
    }

    switch (KEY_Scan())
    {
      case 1U: APP_AdjustTime(1U); break;
      case 2U: APP_AdjustTime(2U); break;
      case 3U: APP_AdjustTime(3U); break;
      default: break;
    }

    DHT11_MaybeRead();
    APP_Process();

    if ((int32_t)(HAL_GetTick() - next_lcd_ms) >= 0)
    {
      LCD_Update();
      next_lcd_ms = HAL_GetTick() + LCD_REFRESH_MS;
    }

    HAL_Delay(2U);
    /* USER CODE END 3 */
  }
}

/* USER CODE BEGIN 4 */

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
  if (huart->Instance == USART1)
  {
    uart_rx_buf[uart_wr] = uart_one_byte;
    uart_wr = (uint16_t)((uart_wr + 1U) % UART_BUF_LEN);
    HAL_UART_Receive_IT(&huart1, &uart_one_byte, 1U);
  }
}

void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
  if (htim->Instance == TIM7)
  {
    SEG7_Scan();
  }
  else if (htim->Instance == TIM6)
  {
    APP_OnTick1Hz();
  }
}

/* USER CODE END 4 */

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  __HAL_RCC_PWR_CLK_ENABLE();
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLM = 4;
  RCC_OscInitStruct.PLL.PLLN = 168;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
  RCC_OscInitStruct.PLL.PLLQ = 4;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV4;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV2;
  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_5) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}

#ifdef USE_FULL_ASSERT
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
