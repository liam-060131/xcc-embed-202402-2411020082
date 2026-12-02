/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include "tim.h"
#include "gpio.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */

/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
/* 灯效模式编号（与实验要求一致）：0=常亮  1=闪烁  2=呼吸 */
#define LED_MODE_CONST   0U
#define LED_MODE_BLINK   1U
#define LED_MODE_BREATH  2U

#define PWM_CCR_MAX      800U   /* 常亮对应的CCR1（ARR=799，低极性点亮） */
#define KEY_DEBOUNCE_MS  20U    /* 按键消抖：20ms低确认按下 / 20ms高确认释放 */
#define BLINK_HALF_MS    500U   /* 闪烁半周期：500ms */
#define BREATH_STEP_MS   5U     /* 呼吸更新间隔：5ms */
#define BREATH_STEP_CCR  4U     /* 呼吸每次增减：4 */
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/

/* USER CODE BEGIN PV */
/* EXTI回调只记录候选事件；主循环用1ms节拍完成消抖与模式切换 */
volatile uint8_t  key_candidate = 0;
volatile uint32_t ms_tick = 0;          /* TIM6 1ms 应用节拍计数 */

static uint8_t  led_mode = LED_MODE_CONST;   /* 上电默认常亮 */
static uint16_t pwm_val = PWM_CCR_MAX;       /* 当前CCR1 */
static int8_t   pwm_dir = 1;                 /* 呼吸方向：+1增 / -1减 */

/* 按键消抖状态机（在主循环中按1ms节拍推进） */
static uint8_t  key_pressed = 0;             /* 已确认按下，防重复触发 */
static uint16_t key_low_ms = 0;              /* 连续低电平计数 */
static uint16_t key_high_ms = 0;             /* 连续高电平计数 */

/* 灯效计时基准 */
static uint32_t blink_ms = 0;                /* 闪烁半周期计时 */
static uint32_t breath_ms = 0;               /* 呼吸步进计时 */
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
/* USER CODE BEGIN PFP */
static void LED_ApplyMode(uint8_t mode);
static void Key_Service(void);
static void LED_Service(void);
/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

/* 切换模式时统一重置亮度、方向、计时基准，保证效果稳定可重复 */
static void LED_ApplyMode(uint8_t mode)
{
  led_mode = mode;
  blink_ms = 0;
  breath_ms = 0;
  pwm_dir = 1;

  switch (mode)
  {
    case LED_MODE_CONST:
      pwm_val = PWM_CCR_MAX;   /* 常亮：CCR1保持800 */
      break;
    case LED_MODE_BLINK:
      pwm_val = PWM_CCR_MAX;   /* 闪烁：从亮开始，500ms后翻转 */
      break;
    case LED_MODE_BREATH:
    default:
      pwm_val = 0U;            /* 呼吸：从最暗开始渐亮 */
      break;
  }
  __HAL_TIM_SET_COMPARE(&htim10, TIM_CHANNEL_1, pwm_val);
}

/* 按键服务：由主循环按 1ms 节拍调用，完成消抖与模式切换 */
static void Key_Service(void)
{
  GPIO_PinState level = HAL_GPIO_ReadPin(GPIOE, GPIO_PIN_0);

  if (key_pressed == 0U)
  {
    /* 未按下：连续20ms低电平确认一次有效按下 */
    if (level == GPIO_PIN_RESET)
    {
      if (key_low_ms < KEY_DEBOUNCE_MS)
      {
        key_low_ms++;
      }
      if (key_low_ms >= KEY_DEBOUNCE_MS)
      {
        key_pressed = 1U;
        key_low_ms = 0;
        key_candidate = 0;
        LED_ApplyMode((uint8_t)((led_mode + 1U) % 3U));  /* 常亮→闪烁→呼吸→常亮 */
      }
    }
    else
    {
      key_low_ms = 0;
    }
  }
  else
  {
    /* 已按下：连续20ms高电平确认释放，之后才允许下一次按下（按住不重复） */
    if (level == GPIO_PIN_SET)
    {
      if (key_high_ms < KEY_DEBOUNCE_MS)
      {
        key_high_ms++;
      }
      if (key_high_ms >= KEY_DEBOUNCE_MS)
      {
        key_pressed = 0U;
        key_high_ms = 0;
        key_candidate = 0;
      }
    }
    else
    {
      key_high_ms = 0;
    }
  }
}

/* 灯效服务：由主循环按 1ms 节拍调用 */
static void LED_Service(void)
{
  switch (led_mode)
  {
    case LED_MODE_CONST:
      /* 常亮：CCR1保持800，无需动作 */
      break;

    case LED_MODE_BLINK:
      /* 闪烁：每500ms在0和800之间切换，完整周期约1s */
      blink_ms++;
      if (blink_ms >= BLINK_HALF_MS)
      {
        blink_ms = 0;
        pwm_val = (pwm_val == 0U) ? PWM_CCR_MAX : 0U;
        __HAL_TIM_SET_COMPARE(&htim10, TIM_CHANNEL_1, pwm_val);
      }
      break;

    case LED_MODE_BREATH:
      /* 呼吸：每5ms更新一次CCR1，每次±4，范围0-800，周期约2s */
      breath_ms++;
      if (breath_ms >= BREATH_STEP_MS)
      {
        breath_ms = 0;
        if (pwm_dir > 0)
        {
          if (pwm_val <= (PWM_CCR_MAX - BREATH_STEP_CCR))
          {
            pwm_val += BREATH_STEP_CCR;
          }
          else
          {
            pwm_val = PWM_CCR_MAX;
            pwm_dir = -1;
          }
        }
        else
        {
          if (pwm_val >= BREATH_STEP_CCR)
          {
            pwm_val -= BREATH_STEP_CCR;
          }
          else
          {
            pwm_val = 0U;
            pwm_dir = 1;
          }
        }
        __HAL_TIM_SET_COMPARE(&htim10, TIM_CHANNEL_1, pwm_val);
      }
      break;

    default:
      break;
  }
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

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_TIM6_Init();
  MX_TIM10_Init();
  /* USER CODE BEGIN 2 */
  /* 启用CCR1预装载：比较值在更新事件时同步生效，避免亮度跳变毛刺 */
  __HAL_TIM_ENABLE_OCxPRELOAD(&htim10, TIM_CHANNEL_1);

  HAL_TIM_PWM_Start(&htim10, TIM_CHANNEL_1);
  HAL_TIM_Base_Start_IT(&htim6);

  LED_ApplyMode(LED_MODE_CONST);   /* 上电默认常亮 */
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {

    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
    /* 所有计时以TIM6的1ms节拍为基准，主循环不做阻塞延时 */
    if (ms_tick != 0U)
    {
      ms_tick = 0;
      Key_Service();     /* 按键消抖 + 模式切换 */
      LED_Service();     /* 常亮/闪烁/呼吸 */
    }
    /* USER CODE END 3 */
}
}
/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** Configure the main internal regulator output voltage
  */
  __HAL_RCC_PWR_CLK_ENABLE();
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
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

  /** Initializes the CPU, AHB and APB buses clocks
  */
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

/* USER CODE BEGIN 4 */

/* EXTI回调：只记录候选事件，不做消抖延时、不运行灯效、不切换模式 */
void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
  if (GPIO_Pin == GPIO_PIN_0)
  {
    key_candidate = 1U;
  }
}

/* TIM6 1ms中断回调：仅提供应用节拍，不处理灯效 */
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
  if (htim->Instance == TIM6)
  {
    if (ms_tick == 0U)
    {
      ms_tick = 1U;
    }
  }
}

/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}


#ifdef USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
