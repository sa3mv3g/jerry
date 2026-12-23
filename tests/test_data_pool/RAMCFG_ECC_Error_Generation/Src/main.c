/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2023 STMicroelectronics.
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
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "data_pool.h"
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
/* First 256 KB of SRAM3 is ECC-protected on STM32H563 (RM0481 Figure 20) */
#define SRAM3_ECC_REGION_SIZE (0x40000UL)

/* Single and Double ECC error counters & diagnostics (inspectable in debugger) */
__IO uint32_t           ECC_SingleError       = 0U;
__IO uint32_t           ECC_DoubleError       = 0U;
__IO uint32_t           g_last_sear           = 0U;
__IO uint32_t           g_last_dear           = 0U;
__IO uint32_t           g_dp_fault_count      = 0U;
__IO uint32_t           g_test_step           = 0U;
__IO uint32_t           g_hw_ecc_tests_passed = 0U;
DataPool_FaultEventType g_dp_last_fault;
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */
#define HW_TEST_ASSERT(cond) \
  do                         \
  {                          \
    if (!(cond))             \
    {                        \
      Error_Handler();       \
    }                        \
  } while (0)
/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/

RAMCFG_HandleTypeDef hramcfg_SRAM3;

/* USER CODE BEGIN PV */
static DataPool_CtxType g_dp_ctx;
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_ICACHE_Init(void);
static void MX_RAMCFG_Init(void);
/* USER CODE BEGIN PFP */
static void SingleErrorDetectionCallback(RAMCFG_HandleTypeDef *hramcfg);
static void DoubleErrorDetectionCallback(RAMCFG_HandleTypeDef *hramcfg);
static void ReportRamcfgError(RAMCFG_HandleTypeDef    *hramcfg,
                              DataPool_EccSeverityType severity);
static void InjectSram3WordError(volatile uint32_t *word_ptr,
                                 uint32_t           corrupted_word);
static void RunDataPoolHwEccTests(void);
/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */
  /* STM32H5xx HAL library initialization:
       - Systick timer is configured by default as source of time base, but user
             can eventually implement his proper time base source (a general purpose
             timer for example or other time source), keeping in mind that Time base
             duration should be kept 1ms since PPP_TIMEOUT_VALUEs are defined and
             handled in milliseconds basis.
       - Set NVIC Group Priority to 4
       - Low Level Initialization
     */
  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */
  /* Initialize LED1 and LED3 : GREEN and RED leds */
  BSP_LED_Init(LED1);
  BSP_LED_Init(LED3);
  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_ICACHE_Init();
  MX_RAMCFG_Init();
  /* USER CODE BEGIN 2 */

  /* Register MSP Init/DeInit callbacks for RAMCFG peripheral */
  if (HAL_RAMCFG_RegisterCallback(&hramcfg_SRAM3, HAL_RAMCFG_MSPINIT_CB_ID, HAL_RAMCFG_MspInit) != HAL_OK)
  {
    Error_Handler();
  }

  if (HAL_RAMCFG_RegisterCallback(&hramcfg_SRAM3, HAL_RAMCFG_MSPDEINIT_CB_ID, HAL_RAMCFG_MspDeInit) != HAL_OK)
  {
    Error_Handler();
  }

  /* Initialize the RAMCFG peripheral */
  if (HAL_RAMCFG_Init(&hramcfg_SRAM3) != HAL_OK)
  {
    Error_Handler();
  }

  /* Erase SRAM3 so all data words and ECC parity bits start clean */
  if (HAL_RAMCFG_Erase(&hramcfg_SRAM3) != HAL_OK)
  {
    Error_Handler();
  }

  /* Start hardware ECC and failing-address latching (ECCE | ALE) on SRAM3 */
  if (HAL_RAMCFG_StartECC(&hramcfg_SRAM3) != HAL_OK)
  {
    Error_Handler();
  }

  /* Register RAMCFG single-bit and double-bit ECC interrupt callbacks */
  if (HAL_RAMCFG_RegisterCallback(&hramcfg_SRAM3, HAL_RAMCFG_SE_DETECT_CB_ID, SingleErrorDetectionCallback) != HAL_OK)
  {
    Error_Handler();
  }

  if (HAL_RAMCFG_RegisterCallback(&hramcfg_SRAM3, HAL_RAMCFG_DE_DETECT_CB_ID, DoubleErrorDetectionCallback) != HAL_OK)
  {
    Error_Handler();
  }

  /* Enable SRAM3 single-bit and double-bit ECC error interrupts */
  if (HAL_RAMCFG_EnableNotification(&hramcfg_SRAM3, (RAMCFG_IT_SINGLEERR | RAMCFG_IT_DOUBLEERR)) != HAL_OK)
  {
    Error_Handler();
  }

  /* Execute end-to-end Data Pool + STM32H563 RAMCFG Hardware ECC tests */
  RunDataPoolHwEccTests();
  g_hw_ecc_tests_passed = 1U;

  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
    HAL_Delay(250);
    BSP_LED_Toggle(LED1);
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

  /** Configure the main internal regulator output voltage
  */
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE0);

  while(!__HAL_PWR_GET_FLAG(PWR_FLAG_VOSRDY)) {}

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_BYPASS_DIGITAL;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLL1_SOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLM = 4;
  RCC_OscInitStruct.PLL.PLLN = 250;
  RCC_OscInitStruct.PLL.PLLP = 2;
  RCC_OscInitStruct.PLL.PLLQ = 2;
  RCC_OscInitStruct.PLL.PLLR = 2;
  RCC_OscInitStruct.PLL.PLLRGE = RCC_PLL1_VCIRANGE_1;
  RCC_OscInitStruct.PLL.PLLVCOSEL = RCC_PLL1_VCORANGE_WIDE;
  RCC_OscInitStruct.PLL.PLLFRACN = 0;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2
                              |RCC_CLOCKTYPE_PCLK3;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV1;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;
  RCC_ClkInitStruct.APB3CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_5) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure the programming delay
  */
  __HAL_FLASH_SET_PROGRAM_DELAY(FLASH_PROGRAMMING_DELAY_2);
}

/**
  * @brief ICACHE Initialization Function
  * @param None
  * @retval None
  */
static void MX_ICACHE_Init(void)
{

  /* USER CODE BEGIN ICACHE_Init 0 */

  /* USER CODE END ICACHE_Init 0 */

  /* USER CODE BEGIN ICACHE_Init 1 */

  /* USER CODE END ICACHE_Init 1 */

  /** Enable instruction cache (default 2-ways set associative cache)
  */
  if (HAL_ICACHE_Enable() != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN ICACHE_Init 2 */

  /* USER CODE END ICACHE_Init 2 */

}

/**
  * @brief RAMCFG Initialization Function
  * @param None
  * @retval None
  */
static void MX_RAMCFG_Init(void)
{

  /* USER CODE BEGIN RAMCFG_Init 0 */

  /* USER CODE END RAMCFG_Init 0 */

  /* USER CODE BEGIN RAMCFG_Init 1 */

  /* USER CODE END RAMCFG_Init 1 */

  /** Initialize RAMCFG SRAM3
  */
  hramcfg_SRAM3.Instance = RAMCFG_SRAM3;
  if (HAL_RAMCFG_Init(&hramcfg_SRAM3) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN RAMCFG_Init 2 */

  /* USER CODE END RAMCFG_Init 2 */

}

/**
  * @brief GPIO Initialization Function
  * @param None
  * @retval None
  */
static void MX_GPIO_Init(void)
{
  /* USER CODE BEGIN MX_GPIO_Init_1 */
  /* USER CODE END MX_GPIO_Init_1 */

  /* GPIO Ports Clock Enable */
  __HAL_RCC_GPIOH_CLK_ENABLE();

  /* USER CODE BEGIN MX_GPIO_Init_2 */
  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */

/**
  * @brief Strong override of Data Pool fault notification hook.
  */
void DataPool_PlatformOnFault(const DataPool_FaultEventType *event)
{
  if (event != NULL)
  {
    g_dp_last_fault = *event;
  }
  g_dp_fault_count += 1U;
}

/**
  * @brief Temporarily stop SRAM3 ECC, write a corrupted 32-bit word without
  *        updating its ECC parity bits, then re-enable SRAM3 ECC.
  */
static void InjectSram3WordError(volatile uint32_t *word_ptr,
                                 uint32_t           corrupted_word)
{
  HW_TEST_ASSERT(HAL_RAMCFG_StopECC(&hramcfg_SRAM3) == HAL_OK);
  *word_ptr = corrupted_word;
  __DSB();
  HW_TEST_ASSERT(HAL_RAMCFG_StartECC(&hramcfg_SRAM3) == HAL_OK);
}

/**
  * @brief Decode the RAMCFG latched error address and forward it to Data Pool.
  */
static void ReportRamcfgError(RAMCFG_HandleTypeDef    *hramcfg,
                              DataPool_EccSeverityType severity)
{
  uint32_t                raw_addr;
  DataPool_HwEccEventType ev;
  DataPool_StatusType     st;

  if (severity == DATA_POOL_ECC_DOUBLE_BIT)
  {
    raw_addr    = HAL_RAMCFG_GetDoubleErrorAddress(hramcfg);
    g_last_dear = raw_addr;
  }
  else
  {
    raw_addr    = HAL_RAMCFG_GetSingleErrorAddress(hramcfg);
    g_last_sear = raw_addr;
  }

  /* On STM32H5 RAMCFG SRAM3, SEAR/DEAR latches the 32-bit word offset inside
   * SRAM3. Convert word offset -> SRAM3 non-secure address. */
  ev.source     = DATA_POOL_MEM_RAM;
  ev.severity   = severity;
  ev.has_addr   = true;
  ev.fault_addr = (raw_addr >= SRAM3_BASE_NS)
                      ? (uintptr_t)raw_addr
                      : (uintptr_t)(SRAM3_BASE_NS + (raw_addr << 2U));

  st = DataPool_ReportHwEccError(&g_dp_ctx, &ev);
  if ((st == DATA_POOL_ERR_NOT_IN_POOL) && (raw_addr < SRAM3_BASE_NS))
  {
    /* Fallback in case silicon reports a byte offset instead of word offset */
    ev.fault_addr = (uintptr_t)(SRAM3_BASE_NS + raw_addr);
    st            = DataPool_ReportHwEccError(&g_dp_ctx, &ev);
  }
  if (st == DATA_POOL_ERR_NOT_IN_POOL)
  {
    /* Final fail-safe: flag all HW_ECC items when exact address is unknown */
    ev.has_addr   = false;
    ev.fault_addr = 0U;
    (void)DataPool_ReportHwEccError(&g_dp_ctx, &ev);
  }
}

/**
  * @brief End-to-end hardware ECC integration test for Data Pool on SRAM3.
  *
  * Step 1: Verify Init, linker placement of HW_ECC item in SRAM3 (0x20050000),
  *         and clean Read/Write with zero ECC interrupts.
  * Step 2: Inject 1-bit SRAM3 error -> verify HW auto-correction returns exact
  *         float value, RAMCFG SE ISR updates Data Pool stats/fault hook, and
  *         item stays HEALTH_OK.
  * Step 3: Inject 2-bit SRAM3 error -> verify RAMCFG DE ISR triggers during
  *         Read, DataPool_Read() fails closed (DATA_POOL_ERR_CORRUPT, caller
  *         buffer untouched), sibling item stays healthy, and recovery via
  *         ResetToDefault/Write restores normal operation.
  */
static void RunDataPoolHwEccTests(void)
{
  const DataPool_ConfigType   *cfg  = DataPool_GetDefaultConfig();
  const DataPool_ItemDescType *desc = NULL;
  volatile uint32_t           *sram3_word_ptr = NULL;
  uint32_t                     orig_word      = 0UL;
  uint16_t                     adc_raw        = 0U;
  float                        read_val       = 0.0F;
  float                        test_val       = 12.5F;
  DataPool_HealthType          health         = DATA_POOL_HEALTH_CORRUPT;
  DataPool_StatsType           stats;
  uintptr_t                    ram_addr;

  /* --- Step 1: Init, SRAM3 placement verification, and clean Read/Write --- */
  g_test_step = 1U;
  HW_TEST_ASSERT(cfg != NULL);
  HW_TEST_ASSERT(DataPool_Init(&g_dp_ctx, cfg) == DATA_POOL_OK);

  desc     = &cfg->descriptors[DATA_POOL_ID_ADC0SCALINGFACTOR];
  ram_addr = (uintptr_t)desc->ram_ptr;

  HW_TEST_ASSERT(desc->protection_class == DATA_POOL_PROT_HW_ECC);
  HW_TEST_ASSERT(desc->ram_size_bytes == sizeof(float));
  HW_TEST_ASSERT((ram_addr >= (uintptr_t)SRAM3_BASE_NS) &&
                 (ram_addr < ((uintptr_t)SRAM3_BASE_NS + SRAM3_ECC_REGION_SIZE)));
  HW_TEST_ASSERT((ram_addr & 3U) == 0U);

  /* Default value read must succeed with zero ECC errors */
  HW_TEST_ASSERT(DataPool_Get_Adc0ScalingFactor(&g_dp_ctx, &read_val) == DATA_POOL_OK);
  HW_TEST_ASSERT(fabsf(read_val - 1.0F) < 1e-6F);

  /* Write normal values to both non-ECC and HW-ECC items */
  HW_TEST_ASSERT(DataPool_Set_Adc0Raw(&g_dp_ctx, 1234U) == DATA_POOL_OK);
  HW_TEST_ASSERT(DataPool_Set_Adc0ScalingFactor(&g_dp_ctx, test_val) == DATA_POOL_OK);
  HW_TEST_ASSERT(DataPool_Get_Adc0ScalingFactor(&g_dp_ctx, &read_val) == DATA_POOL_OK);
  HW_TEST_ASSERT(fabsf(read_val - test_val) < 1e-6F);
  HW_TEST_ASSERT((ECC_SingleError == 0U) && (ECC_DoubleError == 0U));

  /* --- Step 2: Inject 1-bit HW ECC error into Adc0ScalingFactor in SRAM3 --- */
  g_test_step    = 2U;
  sram3_word_ptr = (volatile uint32_t *)desc->ram_ptr;
  (void)memcpy(&orig_word, &test_val, sizeof(orig_word));

  InjectSram3WordError(sram3_word_ptr, orig_word ^ 0x00000001UL);

  read_val = 0.0F;
  HW_TEST_ASSERT(DataPool_Get_Adc0ScalingFactor(&g_dp_ctx, &read_val) == DATA_POOL_OK);
  /* STM32H563 RAMCFG hardware transparently corrects the 1-bit error on read */
  HW_TEST_ASSERT(fabsf(read_val - test_val) < 1e-6F);
  HW_TEST_ASSERT(ECC_SingleError >= 1U);
  HW_TEST_ASSERT(ECC_DoubleError == 0U);

  HW_TEST_ASSERT(DataPool_GetStats(&g_dp_ctx, &stats) == DATA_POOL_OK);
  HW_TEST_ASSERT(stats.hw_ecc_single_bit >= 1U);
  HW_TEST_ASSERT(stats.hw_ecc_double_bit == 0U);

  HW_TEST_ASSERT(DataPool_GetHealth(&g_dp_ctx, DATA_POOL_ID_ADC0SCALINGFACTOR, &health) == DATA_POOL_OK);
  HW_TEST_ASSERT(health == DATA_POOL_HEALTH_OK);
  HW_TEST_ASSERT(g_dp_fault_count >= 1U);
  HW_TEST_ASSERT(g_dp_last_fault.id == DATA_POOL_ID_ADC0SCALINGFACTOR);
  HW_TEST_ASSERT(g_dp_last_fault.severity == DATA_POOL_ECC_SINGLE_BIT);
  HW_TEST_ASSERT(g_dp_last_fault.status == DATA_POOL_OK_CORRECTED);

  /* Rewrite cleanly to scrub the 1-bit error in SRAM3 */
  {
    uint32_t se_before = ECC_SingleError;
    HW_TEST_ASSERT(DataPool_Set_Adc0ScalingFactor(&g_dp_ctx, test_val) == DATA_POOL_OK);
    HW_TEST_ASSERT(DataPool_Get_Adc0ScalingFactor(&g_dp_ctx, &read_val) == DATA_POOL_OK);
    HW_TEST_ASSERT(fabsf(read_val - test_val) < 1e-6F);
    HW_TEST_ASSERT(ECC_SingleError == se_before);
  }

  /* --- Step 3: Inject 2-bit HW ECC error -> fail-closed + recovery --- */
  g_test_step = 3U;
  InjectSram3WordError(sram3_word_ptr, orig_word ^ 0x00000003UL);

  /* Very first read must detect the double-bit fault, fail closed, and leave
   * the caller's sentinel value untouched. */
  read_val = -999.0F;
  HW_TEST_ASSERT(DataPool_Get_Adc0ScalingFactor(&g_dp_ctx, &read_val) == DATA_POOL_ERR_CORRUPT);
  HW_TEST_ASSERT(fabsf(read_val - (-999.0F)) < 1e-6F);
  HW_TEST_ASSERT(ECC_DoubleError >= 1U);

  HW_TEST_ASSERT(DataPool_GetStats(&g_dp_ctx, &stats) == DATA_POOL_OK);
  HW_TEST_ASSERT(stats.hw_ecc_double_bit >= 1U);

  HW_TEST_ASSERT(DataPool_GetHealth(&g_dp_ctx, DATA_POOL_ID_ADC0SCALINGFACTOR, &health) == DATA_POOL_OK);
  HW_TEST_ASSERT(health == DATA_POOL_HEALTH_CORRUPT);
  HW_TEST_ASSERT(g_dp_last_fault.id == DATA_POOL_ID_ADC0SCALINGFACTOR);
  HW_TEST_ASSERT(g_dp_last_fault.severity == DATA_POOL_ECC_DOUBLE_BIT);
  HW_TEST_ASSERT(g_dp_last_fault.status == DATA_POOL_ERR_CORRUPT);

  /* Sibling non-ECC item in SRAM1/SRAM2 must remain unaffected */
  HW_TEST_ASSERT(DataPool_Get_Adc0Raw(&g_dp_ctx, &adc_raw) == DATA_POOL_OK);
  HW_TEST_ASSERT(adc_raw == 1234U);

  /* Recovery via ResetToDefault writes clean data+ECC and clears corrupt state */
  g_test_step = 4U;
  {
    uint32_t de_before = ECC_DoubleError;
    HW_TEST_ASSERT(DataPool_ResetToDefault(&g_dp_ctx, DATA_POOL_ID_ADC0SCALINGFACTOR) == DATA_POOL_OK);
    HW_TEST_ASSERT(DataPool_GetHealth(&g_dp_ctx, DATA_POOL_ID_ADC0SCALINGFACTOR, &health) == DATA_POOL_OK);
    HW_TEST_ASSERT(health == DATA_POOL_HEALTH_DEFAULT);

    HW_TEST_ASSERT(DataPool_Get_Adc0ScalingFactor(&g_dp_ctx, &read_val) == DATA_POOL_OK);
    HW_TEST_ASSERT(fabsf(read_val - 1.0F) < 1e-6F);
    HW_TEST_ASSERT(ECC_DoubleError == de_before);

    /* Subsequent normal Write/Read works cleanly */
    HW_TEST_ASSERT(DataPool_Set_Adc0ScalingFactor(&g_dp_ctx, 25.0F) == DATA_POOL_OK);
    HW_TEST_ASSERT(DataPool_Get_Adc0ScalingFactor(&g_dp_ctx, &read_val) == DATA_POOL_OK);
    HW_TEST_ASSERT(fabsf(read_val - 25.0F) < 1e-6F);
    HW_TEST_ASSERT(ECC_DoubleError == de_before);
  }
}

/**
  * @brief  RAMCFG single error detection callback (ISR context).
  * @param  hramcfg : Pointer to a RAMCFG_HandleTypeDef structure.
  * @retval None
  */
static void SingleErrorDetectionCallback(RAMCFG_HandleTypeDef *hramcfg)
{
  ECC_SingleError++;
  ReportRamcfgError(hramcfg, DATA_POOL_ECC_SINGLE_BIT);
}

/**
  * @brief  RAMCFG double error detection callback (ISR context).
  * @param  hramcfg : Pointer to a RAMCFG_HandleTypeDef structure.
  * @retval None
  */
static void DoubleErrorDetectionCallback(RAMCFG_HandleTypeDef *hramcfg)
{
  ECC_DoubleError++;
  ReportRamcfgError(hramcfg, DATA_POOL_ECC_DOUBLE_BIT);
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
  /* Turn LED3 on */
  BSP_LED_On(LED3);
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
