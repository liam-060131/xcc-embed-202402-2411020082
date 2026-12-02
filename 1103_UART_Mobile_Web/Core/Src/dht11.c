/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    dht11.c
  * @brief   DHT11 single-bus driver.
  *
  * Timing rules implemented here:
  *   - power on: wait at least 2 s before the first read;
  *   - after every completed communication (OK or FAIL): wait at least 2 s;
  *   - 40 bits = humidity int/dec + temperature int/dec + checksum;
  *   - (b0 + b1 + b2 + b3) & 0xFF must equal b4;
  *   - a failed read never overwrites the last valid temperature/humidity;
  *   - failures are classified so a debugger halt is not mixed with a
  *     persistent standalone failure.
  ******************************************************************************
  */
/* USER CODE END Header */

#include "dht11.h"
#include "tim.h"

#define DHT11_PORT      GPIOC
#define DHT11_PIN       GPIO_PIN_13

#define DHT11_WAIT_MS   2000U

static volatile DHT11_Status_t dht_status = DHT11_ST_WAIT;
static volatile uint8_t dht_humi_i = 0;
static volatile uint8_t dht_humi_d = 0;
static volatile uint8_t dht_temp_i = 0;
static volatile uint8_t dht_temp_d = 0;
static volatile uint32_t dht_normal_fail = 0;
static volatile uint32_t dht_debug_pause = 0;
static volatile uint32_t dht_sample_id = 0U;
static volatile uint32_t dht_next_read_ms = DHT11_WAIT_MS;
static volatile uint8_t dht_stall_detected = 0;

static void DHT11_Output(void)
{
  GPIO_InitTypeDef gpio = {0};

  gpio.Pin = DHT11_PIN;
  gpio.Mode = GPIO_MODE_OUTPUT_OD;
  gpio.Pull = GPIO_PULLUP;
  gpio.Speed = GPIO_SPEED_FREQ_HIGH;
  HAL_GPIO_Init(DHT11_PORT, &gpio);
}

static void DHT11_Input(void)
{
  GPIO_InitTypeDef gpio = {0};

  gpio.Pin = DHT11_PIN;
  gpio.Mode = GPIO_MODE_INPUT;
  gpio.Pull = GPIO_PULLUP;
  gpio.Speed = GPIO_SPEED_FREQ_HIGH;
  HAL_GPIO_Init(DHT11_PORT, &gpio);
}

/* Wait until the data line reaches the requested level. 0 = timeout. */
static uint8_t DHT11_WaitLevel(GPIO_PinState level, uint16_t timeout_us)
{
  uint16_t start = TIM6_Now_us();

  while (HAL_GPIO_ReadPin(DHT11_PORT, DHT11_PIN) != level)
  {
    uint16_t delta = (uint16_t)(TIM6_Now_us() - start);

    if (delta > 1000U)
    {
      /* DWT->CYCCNT keeps counting while the core is halted by the debugger. */
      dht_stall_detected = 1;
    }
    if (delta > timeout_us)
    {
      return 0;
    }
  }
  return 1;
}

/* Return 0 = OK, 1 = checksum error, 2 = timeout/no response. */
static uint8_t DHT11_ReadOnce(void)
{
  uint8_t bytes[5] = {0};
  uint8_t sum = 0;

  dht_stall_detected = 0;

  DHT11_Output();
  HAL_GPIO_WritePin(DHT11_PORT, DHT11_PIN, GPIO_PIN_SET);
  TIM6_Delay_us(100);

  /* Start signal: at least 18 ms low, then 20-40 us high. */
  HAL_GPIO_WritePin(DHT11_PORT, DHT11_PIN, GPIO_PIN_RESET);
  TIM6_Delay_us(20000);
  HAL_GPIO_WritePin(DHT11_PORT, DHT11_PIN, GPIO_PIN_SET);
  TIM6_Delay_us(30);

  DHT11_Input();

  /* DHT11 response: ~80 us low followed by ~80 us high. */
  if (!DHT11_WaitLevel(GPIO_PIN_RESET, 120))
  {
    return 2;
  }
  if (!DHT11_WaitLevel(GPIO_PIN_SET, 120))
  {
    return 2;
  }

  for (uint8_t i = 0; i < 40; i++)
  {
    uint16_t high_us;
    uint16_t t0;

    /* Each bit starts with ~50 us low. */
    if (!DHT11_WaitLevel(GPIO_PIN_RESET, 120))
    {
      return 2;
    }
    if (!DHT11_WaitLevel(GPIO_PIN_SET, 120))
    {
      return 2;
    }

    t0 = TIM6_Now_us();
    if (!DHT11_WaitLevel(GPIO_PIN_RESET, 120))
    {
      return 2;
    }
    high_us = (uint16_t)(TIM6_Now_us() - t0);

    if (high_us > 45U)
    {
      bytes[i >> 3] |= (uint8_t)(1U << (7U - (i & 7U)));
    }
  }

  for (uint8_t i = 0; i < 4; i++)
  {
    sum = (uint8_t)(sum + bytes[i]);
  }
  if (sum != bytes[4])
  {
    return 1;
  }

  dht_humi_i = bytes[0];
  dht_humi_d = bytes[1];
  dht_temp_i = bytes[2];
  dht_temp_d = bytes[3];
  return 0;
}

void DHT11_Init(void)
{
  __HAL_RCC_GPIOC_CLK_ENABLE();
  DHT11_Output();
  HAL_GPIO_WritePin(DHT11_PORT, DHT11_PIN, GPIO_PIN_SET);

  dht_status = DHT11_ST_WAIT;
  dht_normal_fail = 0;
  dht_debug_pause = 0;
  dht_next_read_ms = HAL_GetTick() + DHT11_WAIT_MS;
}

void DHT11_MaybeRead(void)
{
  uint32_t start_tick;
  uint32_t elapsed;
  uint8_t result;

  if ((int32_t)(HAL_GetTick() - dht_next_read_ms) < 0)
  {
    return;
  }

  start_tick = HAL_GetTick();
  result = DHT11_ReadOnce();
  elapsed = HAL_GetTick() - start_tick;

  /* Enforce the >= 2 s interval after this communication, success or failure. */
  dht_next_read_ms = HAL_GetTick() + DHT11_WAIT_MS;
  dht_sample_id++;

  if (result == 0U)
  {
    dht_status = DHT11_ST_OK;
    return;
  }

  if (result == 1U)
  {
    dht_status = DHT11_ST_FAIL_CHECKSUM;
    dht_normal_fail++;
    return;
  }

  /*
   * A normal DHT11 frame takes only a few milliseconds.  If the measured
   * elapsed time is huge, the CPU was halted by the debugger during the
   * one-wire transaction; record that separately from a real standalone
   * sensor failure.
   */
  if ((elapsed > 1000U) || dht_stall_detected)
  {
    dht_status = DHT11_ST_FAIL_DEBUG_PAUSE;
    dht_debug_pause++;
  }
  else
  {
    dht_status = DHT11_ST_FAIL_TIMEOUT;
    dht_normal_fail++;
  }
  /* dht_humi_* / dht_temp_* intentionally keep their previous valid values. */
}

DHT11_Status_t DHT11_GetStatus(void)
{
  return dht_status;
}

void DHT11_GetLast(uint8_t *humi_i, uint8_t *humi_d,
                   uint8_t *temp_i, uint8_t *temp_d)
{
  if (humi_i)  *humi_i  = dht_humi_i;
  if (humi_d)  *humi_d  = dht_humi_d;
  if (temp_i)  *temp_i  = dht_temp_i;
  if (temp_d)  *temp_d  = dht_temp_d;
}

uint32_t DHT11_GetNormalFailCount(void)
{
  return dht_normal_fail;
}

uint32_t DHT11_GetDebugPauseCount(void)
{
  return dht_debug_pause;
}

uint32_t DHT11_GetSampleId(void)
{
  return dht_sample_id;
}
