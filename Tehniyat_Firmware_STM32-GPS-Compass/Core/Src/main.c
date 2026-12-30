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

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "compass.h"
#include "gps.h"
#include "module_compass.h"
#include <stdio.h>
#include <string.h>

/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */
/* Everything the Mac needs for the live plot. plot_compass.py reads this
   straight out of the chip's memory through the ST-LINK cable. If you change
   it, change plot_compass.py too. */
typedef struct {
  uint32_t  magic;       /* 0x55535643, so the script knows it found it      */
  uint32_t  count;       /* goes up by 1 with every reading                  */
  uint32_t  state;       /* 0 running, 1 calibrating, 2 sensor error         */
  uint32_t  calibrated;  /* 1 = a calibration is in use                      */
  Compass_t data;
  CompassCal_t cal;
} Telemetry_t;

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
#define READ_PERIOD_MS   20      /* about 45 readings per second */
#define PRINT_PERIOD_MS  200
#define CAL_MIN_MS       15000   /* calibrate for at least 15 s ...      */
#define CAL_TIME_MS      60000   /* ... and give up if not good by 60 s  */

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
I2C_HandleTypeDef hi2c1;

UART_HandleTypeDef huart1;

/* USER CODE BEGIN PV */
volatile Telemetry_t telemetry = { .magic = 0x55535643 };

static Compass_t    compass;
/* Starting offsets, worked out from this board's own readings on 28 Dec 2026.
   Used until a calibration is saved with the blue button. */
static CompassCal_t cal = { { -49, -131, 11 } };

/* The LED ring, clockwise from the front (LD3) */
static const uint16_t ring[8] = {
  LD3_Pin, LD5_Pin, LD7_Pin, LD9_Pin, LD10_Pin, LD8_Pin, LD6_Pin, LD4_Pin
};
#define ALL_LEDS (LD3_Pin|LD4_Pin|LD5_Pin|LD6_Pin|LD7_Pin|LD8_Pin|LD9_Pin|LD10_Pin)

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_I2C1_Init(void);
static void MX_USART1_UART_Init(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
/* Light only these LEDs (0 = all off) */
static void leds(uint16_t pins)
{
  HAL_GPIO_WritePin(GPIOE, ALL_LEDS, GPIO_PIN_RESET);
  if (pins) HAL_GPIO_WritePin(GPIOE, pins, GPIO_PIN_SET);
}

/* Light the LED nearest to north. If we face 90 deg (east), north is 90 deg
   to our left, which is 270 deg clockwise from the front. */
static void show_north(float heading)
{
  int i = (int)((360.0f - heading) / 45.0f + 0.5f) % 8;
  leds(ring[i]);
}

static void share(uint32_t state)
{
  telemetry.state = state;
  memcpy((void *)&telemetry.data, &compass, sizeof(compass));
  memcpy((void *)&telemetry.cal, &cal, sizeof(cal));
  telemetry.count++;
}

/* Everything goes out as text on PC4 at 115200, through the USB adapter:
   the GPS lines unchanged, and our heading as a standard $HCHDM line. */
static void forward_gps(void)
{
  char line[GPS_LINE_MAX];
  int n;
  while ((n = Gps_ReadLine(line)) > 0)
  {
    HAL_UART_Transmit(&huart1, (uint8_t *)line, n, 20);
  }
}

static void print_heading(void)
{
  char body[32], line[40];
  int tenths = (int)(compass.heading * 10.0f + 0.5f) % 3600;
  snprintf(body, sizeof(body), "HCHDM,%d.%d,M", tenths / 10, tenths % 10);
  int n = Nmea_Wrap(line, sizeof(line), body);
  HAL_UART_Transmit(&huart1, (uint8_t *)line, n, 20);
}

static void sensor_error(void)
{
  share(2);
  forward_gps();                /* the GPS keeps working without the compass */
  leds(HAL_GetTick() / 250 % 2 ? LD3_Pin | LD10_Pin : 0);   /* both reds blink */
}

/* Blue button: turn the board slowly in a flat circle, then keep turning while
   tilting it about 45 degrees each way, until the running light stops. All LEDs on = saved. Both reds on = not turned enough. */
static void calibrate(void)
{
  CompassCal_t new_cal;
  uint32_t start = HAL_GetTick();
  HAL_StatusTypeDef good = HAL_ERROR;

  Compass_CalStart();
  while (good != HAL_OK && HAL_GetTick() - start < CAL_TIME_MS)
  {
    if (Compass_Read(&compass, &cal) == HAL_OK)
    {
      Compass_CalAdd(compass.mag_raw);
      share(1);
    }
    leds(ring[HAL_GetTick() / 80 % 8]);
    forward_gps();
    if (HAL_GetTick() - start > CAL_MIN_MS)
    {
      good = Compass_CalFinish(&new_cal);
    }
    HAL_Delay(READ_PERIOD_MS);
  }

  if (good == HAL_OK && Compass_CalSave(&new_cal) == HAL_OK)
  {
    cal = new_cal;
    telemetry.calibrated = 1;
    leds(ALL_LEDS);
  }
  else
  {
    leds(LD3_Pin | LD10_Pin);
  }
  HAL_Delay(1500);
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
  MX_I2C1_Init();
  MX_USART1_UART_Init();
  /* USER CODE BEGIN 2 */
  Gps_Init();
  telemetry.calibrated = Compass_CalLoad(&cal);
  while (Compass_Init(&hi2c1) != HAL_OK)
  {
    sensor_error();
    HAL_Delay(100);
  }
  uint32_t last_print = 0;

  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
    if (HAL_GPIO_ReadPin(B1_GPIO_Port, B1_Pin) == GPIO_PIN_SET)
    {
      calibrate();
    }

    forward_gps();
    ModuleCompass_Poll();

    if (Compass_Read(&compass, &cal) == HAL_OK)
    {
      share(0);
      show_north(compass.heading);
      if (HAL_GetTick() - last_print >= PRINT_PERIOD_MS)
      {
        last_print = HAL_GetTick();
        print_heading();
      }
    }
    else
    {
      sensor_error();
    }
    HAL_Delay(READ_PERIOD_MS);
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};
  RCC_PeriphCLKInitTypeDef PeriphClkInit = {0};

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSI;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSI;
  RCC_OscInitStruct.PLL.PLLMUL = RCC_PLL_MUL6;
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
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV2;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_0) != HAL_OK)
  {
    Error_Handler();
  }
  PeriphClkInit.PeriphClockSelection = RCC_PERIPHCLK_USART1|RCC_PERIPHCLK_I2C1;
  PeriphClkInit.Usart1ClockSelection = RCC_USART1CLKSOURCE_PCLK2;
  PeriphClkInit.I2c1ClockSelection = RCC_I2C1CLKSOURCE_HSI;
  if (HAL_RCCEx_PeriphCLKConfig(&PeriphClkInit) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief I2C1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_I2C1_Init(void)
{

  /* USER CODE BEGIN I2C1_Init 0 */

  /* USER CODE END I2C1_Init 0 */

  /* USER CODE BEGIN I2C1_Init 1 */

  /* USER CODE END I2C1_Init 1 */
  hi2c1.Instance = I2C1;
  hi2c1.Init.Timing = 0x00201D2B;
  hi2c1.Init.OwnAddress1 = 0;
  hi2c1.Init.AddressingMode = I2C_ADDRESSINGMODE_7BIT;
  hi2c1.Init.DualAddressMode = I2C_DUALADDRESS_DISABLE;
  hi2c1.Init.OwnAddress2 = 0;
  hi2c1.Init.OwnAddress2Masks = I2C_OA2_NOMASK;
  hi2c1.Init.GeneralCallMode = I2C_GENERALCALL_DISABLE;
  hi2c1.Init.NoStretchMode = I2C_NOSTRETCH_DISABLE;
  if (HAL_I2C_Init(&hi2c1) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Analogue filter
  */
  if (HAL_I2CEx_ConfigAnalogFilter(&hi2c1, I2C_ANALOGFILTER_ENABLE) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Digital filter
  */
  if (HAL_I2CEx_ConfigDigitalFilter(&hi2c1, 0) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN I2C1_Init 2 */

  /* USER CODE END I2C1_Init 2 */

}

/**
  * @brief USART1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_USART1_UART_Init(void)
{

  /* USER CODE BEGIN USART1_Init 0 */

  /* USER CODE END USART1_Init 0 */

  /* USER CODE BEGIN USART1_Init 1 */

  /* USER CODE END USART1_Init 1 */
  huart1.Instance = USART1;
  huart1.Init.BaudRate = 115200;
  huart1.Init.WordLength = UART_WORDLENGTH_8B;
  huart1.Init.StopBits = UART_STOPBITS_1;
  huart1.Init.Parity = UART_PARITY_NONE;
  huart1.Init.Mode = UART_MODE_TX_RX;
  huart1.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart1.Init.OverSampling = UART_OVERSAMPLING_16;
  huart1.Init.OneBitSampling = UART_ONE_BIT_SAMPLE_DISABLE;
  huart1.AdvancedInit.AdvFeatureInit = UART_ADVFEATURE_NO_INIT;
  if (HAL_UART_Init(&huart1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN USART1_Init 2 */

  /* USER CODE END USART1_Init 2 */

}

/**
  * @brief GPIO Initialization Function
  * @param None
  * @retval None
  */
static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};
  /* USER CODE BEGIN MX_GPIO_Init_1 */

  /* USER CODE END MX_GPIO_Init_1 */

  /* GPIO Ports Clock Enable */
  __HAL_RCC_GPIOE_CLK_ENABLE();
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_GPIOF_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(CS_I2C_SPI_GPIO_Port, CS_I2C_SPI_Pin, GPIO_PIN_SET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOE, LD4_Pin|LD3_Pin|LD5_Pin|LD7_Pin
                          |LD9_Pin|LD10_Pin|LD8_Pin|LD6_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pins : CS_I2C_SPI_Pin LD4_Pin LD3_Pin LD5_Pin
                           LD7_Pin LD9_Pin LD10_Pin LD8_Pin
                           LD6_Pin */
  GPIO_InitStruct.Pin = CS_I2C_SPI_Pin|LD4_Pin|LD3_Pin|LD5_Pin
                          |LD7_Pin|LD9_Pin|LD10_Pin|LD8_Pin
                          |LD6_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOE, &GPIO_InitStruct);

  /*Configure GPIO pin : B1_Pin */
  GPIO_InitStruct.Pin = B1_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(B1_GPIO_Port, &GPIO_InitStruct);

  /* USER CODE BEGIN MX_GPIO_Init_2 */

  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */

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
