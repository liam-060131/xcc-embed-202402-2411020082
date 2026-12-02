/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    app.c
  * @brief   1103_UART_Mobile_Web business layer.
  *          Owns the software clock, the DHT11 sampling pipeline and the
  *          USART1 text protocol (ENV / ERR / ACK / TIME).
  *
  *          Host <-> device link (USART1, PA9/PA10, 115200 8N1):
  *            ENV,<ti>,<td>,<hi>,<hd>,<seq>,<tick_ms>\r\n
  *            ERR,<code>,<seq>\r\n
  *            ACK,OK\r\n | ACK,REJECT\r\n
  *            TIME,<y>,<m>,<d>,<w>,<h>,<mi>,<s>\r\n     (text downlink)
  *            0xFF + 7 raw bytes [y-2000,m,d,w,h,mi,s] (legacy-compatible)
  *
  *          0xFF is the boundary-reset probe: it discards any partial frame
  *          left in the RX state machine after a disconnect, so the next
  *          seven bytes are guaranteed to be byte 0 of a fresh time frame.
  ******************************************************************************
  */
/* USER CODE END Header */

#include "app.h"
#include "usart.h"
#include "dht11.h"
#include <stdio.h>
#include <string.h>

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
#define APP_ENV_INTERVAL_MS   2000U   /* match the original DHT11 experiment */
/* USER CODE END PD */

/* Private variables ---------------------------------------------------------*/
/* USER CODE BEGIN PV */
static volatile App_Clock_t sys_clock = {2026U, 12U, 1U, 2U, 16U, 30U, 0U};

static char     rx_line[APP_LINE_MAX];
static uint16_t rx_line_len = 0U;

static uint8_t  bin_frame[APP_RX_FRAME_LEN];
static uint8_t  bin_index = 0U;
static uint8_t  bin_mode = 0U;          /* set after 0xFF boundary probe */

static uint32_t last_sample_id = 0U;
static char     tx_buf[APP_LINE_MAX];
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
/* USER CODE BEGIN PFP */
static uint8_t  Clock_IsLeap(uint16_t year);
static uint8_t  Clock_DaysInMonth(uint16_t year, uint8_t month);
static uint8_t  Clock_IsValid(App_Clock_t *c);
static void     Clock_Tick(void);
static void     APP_SendLine(const char *s);
static void     APP_SendAck(uint8_t ok);
static void     APP_ParseTextLine(void);
static void     APP_ParseBinaryFrame(void);
static void     APP_ReportSample(uint32_t sample_id);
static void     APP_AppendRx(uint8_t byte);
/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

static uint8_t Clock_IsLeap(uint16_t year)
{
  return (uint8_t)(((year % 4U == 0U) && (year % 100U != 0U)) ||
                   (year % 400U == 0U));
}

static uint8_t Clock_DaysInMonth(uint16_t year, uint8_t month)
{
  static const uint8_t days[12] = {
    31U, 28U, 31U, 30U, 31U, 30U, 31U, 31U, 30U, 31U, 30U, 31U
  };

  if ((month < 1U) || (month > 12U))
  {
    return 0U;
  }
  if ((month == 2U) && Clock_IsLeap(year))
  {
    return 29U;
  }
  return days[month - 1U];
}

static uint8_t Clock_IsValid(App_Clock_t *c)
{
  if ((c->year < 2000U) || (c->year > 2099U)) return 0U;
  if ((c->month < 1U) || (c->month > 12U)) return 0U;
  if ((c->day < 1U) || (c->day > Clock_DaysInMonth(c->year, c->month))) return 0U;
  if ((c->week < 1U) || (c->week > 7U)) return 0U;
  if (c->hour > 23U) return 0U;
  if ((c->minute > 59U) || (c->second > 59U)) return 0U;
  return 1U;
}

static void Clock_Tick(void)
{
  App_Clock_t c = APP_GetClock();

  c.second++;
  if (c.second > 59U) { c.second = 0U; c.minute++; }
  if (c.minute > 59U) { c.minute = 0U; c.hour++; }
  if (c.hour > 23U)
  {
    c.hour = 0U;
    c.day++;
    c.week = (uint8_t)(c.week >= 7U ? 1U : c.week + 1U);
    if (c.day > Clock_DaysInMonth(c.year, c.month))
    {
      c.day = 1U;
      c.month++;
      if (c.month > 12U) { c.month = 1U; c.year++; }
    }
  }

  __disable_irq();
  sys_clock = c;
  __enable_irq();
}

static void APP_SendLine(const char *s)
{
  HAL_UART_Transmit(&huart1, (uint8_t *)s, (uint16_t)strlen(s), 30U);
}

static void APP_SendAck(uint8_t ok)
{
  (void)snprintf(tx_buf, sizeof(tx_buf), "ACK,%s\r\n", ok ? "OK" : "REJECT");
  APP_SendLine(tx_buf);
}

/* 0xFF = boundary-reset probe only. It drops any partial frame left over
 * from a disconnect, then the following bytes are parsed NORMALLY. The host
 * sends 0xFF + "TIME,...\r\n" (text), so after 0xFF we must stay in text mode.
 *
 * Legacy bare 7-byte binary frames [year-2000,m,d,w,h,mi,s] are still
 * accepted: such a frame starts with a non-printable byte (year offset,
 * typically <=99), whereas a text command starts with 'T' of "TIME".
 * We detect that by the first byte being < 0x20 (control range). */
static void APP_AppendRx(uint8_t byte)
{
  if (byte == APP_SYNC_BYTE)
  {
    /* Reset every partial-frame state; stay in text mode afterwards. */
    rx_line_len = 0U;
    bin_index = 0U;
    bin_mode = 0U;
    return;
  }

  /* Legacy binary frame: starts with a raw non-printable year byte. */
  if (bin_mode == 0U && rx_line_len == 0U && byte < 0x20U)
  {
    bin_mode = 1U;
  }
  if (bin_mode != 0U)
  {
    bin_frame[bin_index++] = byte;
    if (bin_index >= APP_RX_FRAME_LEN)
    {
      bin_index = 0U;
      bin_mode = 0U;
      APP_ParseBinaryFrame();
    }
    return;
  }

  /* Text downlink: one CRLF-terminated command per line. */
  if (byte == '\r')
  {
    return;
  }
  if (byte == '\n')
  {
    rx_line[rx_line_len] = '\0';
    APP_ParseTextLine();
    rx_line_len = 0U;
    return;
  }
  if (rx_line_len < (APP_LINE_MAX - 1U))
  {
    rx_line[rx_line_len++] = (char)byte;
  }
  else
  {
    rx_line_len = 0U;   /* oversized line: drop it */
  }
}

static void APP_ParseBinaryFrame(void)
{
  App_Clock_t pending;

  pending.year   = (uint16_t)(2000U + bin_frame[0]);
  pending.month  = bin_frame[1];
  pending.day    = bin_frame[2];
  pending.week   = bin_frame[3];
  pending.hour   = bin_frame[4];
  pending.minute = bin_frame[5];
  pending.second = bin_frame[6];

  if (Clock_IsValid(&pending))
  {
    __disable_irq();
    sys_clock = pending;
    __enable_irq();
    APP_SendAck(1U);
  }
  else
  {
    APP_SendAck(0U);
  }
}

static void APP_ParseTextLine(void)
{
  App_Clock_t pending;
  unsigned int y, mo, d, w, h, mi, s;

  if (strncmp(rx_line, "TIME,", 5U) != 0U)
  {
    return;
  }

  if (sscanf(&rx_line[5U], "%u,%u,%u,%u,%u,%u,%u",
             &y, &mo, &d, &w, &h, &mi, &s) != 7)
  {
    APP_SendAck(0U);
    return;
  }

  pending.year   = (uint16_t)y;
  pending.month  = (uint8_t)mo;
  pending.day    = (uint8_t)d;
  pending.week   = (uint8_t)w;
  pending.hour   = (uint8_t)h;
  pending.minute = (uint8_t)mi;
  pending.second = (uint8_t)s;

  if (Clock_IsValid(&pending))
  {
    __disable_irq();
    sys_clock = pending;
    __enable_irq();
    APP_SendAck(1U);
  }
  else
  {
    /* Illegal date/time never touches the running clock (T6). */
    APP_SendAck(0U);
  }
}

static void APP_ReportSample(uint32_t sample_id)
{
  uint8_t hi, hd, ti, td;
  DHT11_Status_t st;

  DHT11_GetLast(&hi, &hd, &ti, &td);
  st = DHT11_GetStatus();

  if (st == DHT11_ST_OK)
  {
    (void)snprintf(tx_buf, sizeof(tx_buf),
                   "ENV,%u,%u,%u,%u,%lu,%lu\r\n",
                   (unsigned int)ti, (unsigned int)td,
                   (unsigned int)hi, (unsigned int)hd,
                   (unsigned long)sample_id,
                   (unsigned long)HAL_GetTick());
  }
  else
  {
    const char *code;
    switch (st)
    {
      case DHT11_ST_FAIL_CHECKSUM:   code = "CHECKSUM"; break;
      case DHT11_ST_FAIL_DEBUG_PAUSE: code = "DEBUG_PAUSE"; break;
      case DHT11_ST_FAIL_TIMEOUT:
      default:                       code = "TIMEOUT"; break;
    }
    (void)snprintf(tx_buf, sizeof(tx_buf),
                   "ERR,%s,%lu\r\n", code, (unsigned long)sample_id);
  }
  APP_SendLine(tx_buf);
}

/* USER CODE END 0 */

/* Exported functions --------------------------------------------------------*/
/* USER CODE BEGIN 1 */

void APP_Init(void)
{
  rx_line_len = 0U;
  bin_index = 0U;
  bin_mode = 0U;
  last_sample_id = DHT11_GetSampleId();
}

void APP_OnUartByte(uint8_t byte)
{
  APP_AppendRx(byte);
}

void APP_OnTick1Hz(void)
{
  Clock_Tick();
}

void APP_Process(void)
{
  uint32_t sid = DHT11_GetSampleId();

  if (sid != last_sample_id)
  {
    last_sample_id = sid;
    APP_ReportSample(sid);
  }
}

void APP_AdjustTime(uint8_t field)
{
  App_Clock_t c = APP_GetClock();

  if (field == 1U)       { c.hour = (uint8_t)((c.hour + 1U) % 24U); }
  else if (field == 2U)  { c.minute = (uint8_t)((c.minute + 1U) % 60U); }
  else if (field == 3U)  { c.second = (uint8_t)((c.second + 1U) % 60U); }

  __disable_irq();
  sys_clock = c;
  __enable_irq();
}

App_Clock_t APP_GetClock(void)
{
  App_Clock_t c;
  __disable_irq();
  c = sys_clock;
  __enable_irq();
  return c;
}

/* USER CODE END 1 */
