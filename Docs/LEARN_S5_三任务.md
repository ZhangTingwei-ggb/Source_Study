# S5　三任务数据管道与 UI

> **依赖阶段**：S0 + S1 + S2（FreeRTOS 三任务骨架）+ **S3（LCD/FSMC）** + **S4（DHT11/ADC）全部完成并通过验证清单**。
> **目标**：把 S3 的静态屏和 S4 的采样接起来，得到完整三行读数、状态行和 OK/E 计数；理解"两条队列 + 一个快照 + 定长字符串覆盖"这套数据管道。
> **对照答案**：原工程 `Source/Core/Src/main.c`、`Source/Core/App/app_shared.h`（只读，不要改原工程）。
> 本阶段**不碰串口协议、Flash 参数、低功耗**——那些分别是 S6~S10 的事。

---

## S5.0 数据管道长什么样

```
        Dht11Task (prio 3)                 LcdTask (prio 2)          UartTask (prio 4)
        ─────────────────                  ────────────────          ──────────────────
        DHT11_Read()                       xQueueReceive(            S5: 只排空队列
        BSP_ADC_ReadRaw()                    q_sensor2display,        S6~S8: 真正发帧
             │                              portMAX_DELAY )
             ▼                                    │
        SensorData_t data                          ▼
             ├──► g_latest (单写者快照)          LCD_ShowString() 定长覆盖
             ├──► q_sensor2display (深1, Overwrite)
             └──► q_sensor2uart    (深5, 丢则 0 超时)
```

三条通道各有分工：

| 通道 | 深度 | 写法 | 为什么 |
|---|---|---|---|
| `q_sensor2display` | 1 | `xQueueOverwrite` | 显示永远只要**最新**值；屏幕慢也不该积压旧数据 |
| `q_sensor2uart` | 5 | `xQueueSend(..., 0)` | 上报帧可以排队，UART 忙时最多攒 5 帧，满了就丢，不阻塞采集 |
| `g_latest` | — | 只有 `Dht11Task` 写 | 供以后 Modbus 直接读的快照；单写者，无需互斥量 |

任务优先级：**UartTask(4) > Dht11Task(3) > LcdTask(2)**。LCD 最低，刷屏期间不会抢采集和协议响应。

---

## S5.1 文件 1：`Core/App/app_shared.h`（整份敲）

在 `Source_Study/Core/App/` 下新建，照敲：

```c
#ifndef __APP_SHARED_H
#define __APP_SHARED_H

/* 各任务之间共享的数据类型和内核对象, 放这里避免循环包含。 */

#include "main.h"
#include "FreeRTOS.h"
#include "queue.h"
#include "task.h"

/* 统一传感器数据包: 采集任务 -> 显示任务 / 串口任务 */
typedef struct
{
    int16_t  temp_x10;      /* 温度 x10, 如 235 = 23.5C (DHT11 只有整数, x10 后个位恒 0) */
    uint16_t humi_x10;      /* 湿度 x10 */
    uint16_t volt_mv;       /* ADC 电压, 毫伏 */
    uint8_t  valid;         /* 1 = DHT11 校验通过 */
    uint32_t timestamp;     /* xTaskGetTickCount 快照 */
} SensorData_t;

extern QueueHandle_t      q_sensor2display;   /* 深 1, 最新值覆盖 */
extern QueueHandle_t      q_sensor2uart;      /* 深 5, 上报帧排队 */
extern TaskHandle_t       uartTaskHandle;     /* 串口空闲中断唤醒用 */
extern volatile SensorData_t g_latest;        /* 最新采样, Modbus 直接读 */

#endif /* __APP_SHARED_H */
```

> `uartTaskHandle` 现在还没人用，S6 的 USART1 空闲中断会用它来 `vTaskNotifyGiveFromISR()` 唤醒串口任务。
> `volatile` 表示这份快照会被任务外的代码读，编译器不要把它优化掉。

---

## S5.2 文件 2：`Core/Src/main.c`（S5 阶段可编译的完整版）

整份替换你 `Source_Study/Core/Src/main.c`。它基于原工程 `main.c` 改造，有三处**刻意降级**，注释里都标了：

1. `Param_GetPeriodMs()` → **固定 `2000U`**（S9 换成 Flash 参数）；
2. `BSP_LP_EnterStopSec(sec)` → **整段换成 `vTaskDelay(2000ms)`**（S10 换成 Stop + RTC 闹钟）；
3. `BSP_UART_Init()` / `BSP_LP_Init()` / `Param_Load()` **先注释掉**（对应模块 S6/S10/S9 才写），`UartTask` 暂时只排空队列。

三任务的 UI 逻辑、`UI_DrawStatic()`、两条队列、`g_latest` 全部保留原样。

```c
/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body (S5 阶段可编译版)
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include <stdio.h>

#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"

#include "lcd.h"
#include "dht11.h"
#include "app_shared.h"
#include "bsp_adc.h"
/* S6~S10 才加：bsp_uart_dma.h / bsp_lowpower.h / param_storage.h
 *             custom_protocol.h / modbus_rtu.h —— 现在 include 会编译失败 */
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */
/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
/* 栈深度单位是"字"：256 * 4 = 1KB。LcdTask 调 snprintf，栈给足。 */
#define TASK_STACK_DEPTH        256U

/* 优先级：uart(4) > dht11(3) > lcd(2)，显示任务最低。 */
#define DHT11_TASK_PRIO         3U
#define UART_TASK_PRIO          4U
#define LCD_TASK_PRIO           2U
#define UART_TASK_STACK_DEPTH   256U

/* ---------------------------------------------------------------------------
 * UI layout - PORTRAIT 240 x 320
 * ---------------------------------------------------------------------------
 * The font is 16 x 24 px, so a 240 px line holds 15 characters. That is the
 * only real constraint here: every string below has to end before x = 239.
 *
 *   8    DHT11 MONITOR     heading (13 chars)
 *   44   Temperature       caption
 *   72   23.5 C            reading (6 chars, fixed)
 *   108  Humidity          caption
 *   136  45.0 %            reading (6 chars, fixed)
 *   172  Voltage           caption
 *   200  3.30 V            reading (6 chars, fixed)
 *   236  Status: OK        status line (12 chars, fixed)
 *   272  OK:12   E:0       counters, one line, 14 chars fixed
 * ------------------------------------------------------------------------- */
#define UI_X            12U     /* left margin, shared by every line */
#define UI_TITLE_Y      8U
#define UI_TEMP_LBL_Y   44U
#define UI_TEMP_VAL_Y   72U
#define UI_HUMI_LBL_Y   108U
#define UI_HUMI_VAL_Y   136U
#define UI_VOLT_LBL_Y   172U
#define UI_VOLT_VAL_Y   200U
#define UI_STAT_Y       236U
#define UI_CNT_Y        272U

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */
/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
SRAM_HandleTypeDef hsram1;

/* USER CODE BEGIN PV */
/* Data channels, defined here (declared in app_shared.h):
 * q_sensor2display: depth 1 + xQueueOverwrite, always newest sample only.
 * q_sensor2uart: depth 5, upload frames queue up if the uart task is busy.
 * g_latest: newest sample snapshot for the Modbus task (single writer). */
QueueHandle_t        q_sensor2display = NULL;
QueueHandle_t        q_sensor2uart    = NULL;
TaskHandle_t         uartTaskHandle   = NULL;
volatile SensorData_t g_latest = { 0, 0, 0, 0, 0 };

static TaskHandle_t  dht11TaskHandle = NULL;
static TaskHandle_t  lcdTaskHandle   = NULL;
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_FSMC_Init(void);
/* USER CODE BEGIN PFP */
static void Dht11Task( void *argument );    /* sampling: DHT11 + ADC */
static void LcdTask( void *argument );      /* display: refresh on new data   */
static void UartTask( void *argument );     /* S5: 空壳；S6~S8 才完整 */
static void UI_DrawStatic( void );          /* draw the fixed labels          */
/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

/**
  * @brief  Draw what is drawn only once: the title bar plus fixed labels
  */
static void UI_DrawStatic( void )
{
    char cnt[ 16 ];

    LCD_Clear( LCD_COLOR_BG );

    LCD_ShowString( UI_X, UI_TITLE_Y,    "DHT11 MONITOR", LCD_COLOR_TEXT );
    LCD_ShowString( UI_X, UI_TEMP_LBL_Y, "Temperature",   LCD_COLOR_LABEL );
    LCD_ShowString( UI_X, UI_HUMI_LBL_Y, "Humidity",      LCD_COLOR_LABEL );
    LCD_ShowString( UI_X, UI_VOLT_LBL_Y, "Voltage",       LCD_COLOR_LABEL );

    /* Placeholders, each exactly as long as a real reading (6 chars), so the
     * first sample overwrites them without leaving anything behind. */
    LCD_ShowString( UI_X, UI_TEMP_VAL_Y, "--.- C", LCD_COLOR_LABEL );
    LCD_ShowString( UI_X, UI_HUMI_VAL_Y, "--.- %", LCD_COLOR_LABEL );
    LCD_ShowString( UI_X, UI_VOLT_VAL_Y, "-.-- V", LCD_COLOR_LABEL );

    /* Exactly 12 characters, like "Status: OK  " and "Status: ERR " below, so
     * all three states overwrite each other cleanly. */
    LCD_ShowString( UI_X, UI_STAT_Y, "Status: WAIT", LCD_COLOR_WARN );

    /* 14 chars fixed, same format string as the live counters below. */
    snprintf( cnt, sizeof( cnt ), "OK:%-4lu E:%-4lu", 0UL, 0UL );
    LCD_ShowString( UI_X, UI_CNT_Y, cnt, LCD_COLOR_LABEL );
}

/**
  * @brief  Sampling task
  * @note   DHT11_Init() calls vTaskDelay() internally, so it must be
  *         called after the scheduler has started (that is, from a task
  *         body); it cannot go in main().
  */
static void Dht11Task( void *argument )
{
    DHT11_Data_t dht;
    SensorData_t data;

    ( void ) argument;

    DHT11_Init();           /* start DWT, pull the bus high, wait 1 s to
                             * get past the power-on unstable period */

    for( ;; )
    {
        /* A failed read is still forwarded, so the screen shows an error state
         * instead of freezing on the last good value */
        if( DHT11_Read( &dht ) == 0U )
        {
            data.temp_x10 = 0;
            data.humi_x10 = 0U;
            data.valid    = 0U;
        }
        else
        {
            data.temp_x10 = ( int16_t )( ( int16_t ) dht.temp_int * 10 +
                                         dht.temp_dec );
            data.humi_x10 = ( uint16_t )( ( uint16_t ) dht.humi_int * 10U +
                                          dht.humi_dec );
            data.valid    = 1U;
        }

        /* ADC 电位器电压, 每次采样都读, 和温湿度打进同一个包 */
        data.volt_mv  = BSP_ADC_ToMillivolt( BSP_ADC_ReadRaw() );
        data.timestamp = xTaskGetTickCount();

        g_latest = data;    /* Modbus 从站以后直接读这份快照（单写者） */

        /* Display queue: depth 1 + Overwrite, never blocks. Uart queue:
         * depth 5, drop (0 timeout) if the uart task is backed up. */
        xQueueOverwrite( q_sensor2display, &data );
        xQueueSend( q_sensor2uart, &data, 0 );

        /* ---------------------------------------------------------------
         * S5 临时实现：固定 2000ms。
         * S9：uint32_t period = Param_GetPeriodMs();  // Flash 参数可改
         * S10：整秒部分 BSP_LP_EnterStopSec(sec)，零头 vTaskDelay(rem)。
         * DHT11 datasheet 要求两次采样间隔 >= 1s，2000ms 满足。
         * --------------------------------------------------------------- */
        uint32_t period = 2000U;
        vTaskDelay( pdMS_TO_TICKS( period ) );
    }
}

/**
  * @brief  Display task: block on the queue, refresh whenever data arrives
  */
static void LcdTask( void *argument )
{
    SensorData_t data;
    char buf[ 16 ];         /* longest string is "OK:9999 E:9999" = 14 chars */
    uint32_t okCnt  = 0U;
    uint32_t errCnt = 0U;

    ( void ) argument;

    LCD_Init();             /* FSMC must already have been configured by
                             * MX_FSMC_Init() */
    UI_DrawStatic();

    for( ;; )
    {
        /* Block here while there is no data: costs no CPU */
        if( xQueueReceive( q_sensor2display, &data, portMAX_DELAY ) != pdPASS )
        {
            continue;
        }

        /* Voltage is shown on every refresh, good or bad sample alike. */
        snprintf( buf, sizeof( buf ), "%d.%02d V",
                  data.volt_mv / 1000U, ( data.volt_mv % 1000U ) / 10U );
        LCD_ShowString( UI_X, UI_VOLT_VAL_Y, buf, LCD_COLOR_TEXT );

        if( data.valid != 0U )
        {
            okCnt++;

            /* "%2d.%d C" is always 6 characters (" 9.5 C" as well as "23.5 C"),
             * so it overwrites the previous reading exactly. */
            snprintf( buf, sizeof( buf ), "%2d.%d C",
                      data.temp_x10 / 10, data.temp_x10 % 10 );
            LCD_ShowString( UI_X, UI_TEMP_VAL_Y, buf, LCD_COLOR_TEMP );

            snprintf( buf, sizeof( buf ), "%2d.%d %%",
                      data.humi_x10 / 10U, data.humi_x10 % 10U );
            LCD_ShowString( UI_X, UI_HUMI_VAL_Y, buf, LCD_COLOR_HUMI );

            LCD_ShowString( UI_X, UI_STAT_Y, "Status: OK  ", LCD_COLOR_OK );
        }
        else
        {
            errCnt++;

            /* The same 6 characters as a real reading, so the error text erases
             * the old value instead of leaving a stray digit behind. */
            LCD_ShowString( UI_X, UI_TEMP_VAL_Y, "--.- C", LCD_COLOR_ERR );
            LCD_ShowString( UI_X, UI_HUMI_VAL_Y, "--.- %", LCD_COLOR_ERR );

            LCD_ShowString( UI_X, UI_STAT_Y, "Status: ERR ", LCD_COLOR_ERR );
        }

        /* Fixed 14 chars ("OK:12   E:0   "): "%-4lu" is a MINIMUM width, so a
         * longer count would push past the right edge where the address
         * counter wraps it back left as garbage. Clamp at 9999. */
        snprintf( buf, sizeof( buf ), "OK:%-4lu E:%-4lu",
                  ( okCnt  > 9999UL ) ? 9999UL : okCnt,
                  ( errCnt > 9999UL ) ? 9999UL : errCnt );
        LCD_ShowString( UI_X, UI_CNT_Y, buf, LCD_COLOR_LABEL );
    }
}

/**
  * @brief  Uart task —— S5 阶段只是空壳
  * @note   S6 加 BSP_UART_Init + DMA 空闲中断；
  *         S7 加 CProto_BuildUpload / 0x01 上报；
  *         S8 加 Modbus RTU 从站和双协议分流。
  *         现在只把 q_sensor2uart 排空，避免队列堵住采集任务。
  */
static void UartTask( void *argument )
{
    SensorData_t s;

    ( void ) argument;

    for( ;; )
    {
        while( xQueueReceive( q_sensor2uart, &s, 0 ) == pdPASS )
        {
            /* S7: n = CProto_BuildUpload(&s, tx, sizeof(tx));
             *     BSP_UART_Send(tx, n);  —— 现在先丢弃 */
        }

        vTaskDelay( pdMS_TO_TICKS( 20 ) );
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
  /* Queues must exist before the tasks start. Display queue depth 1
   * (newest-only), uart upload queue depth 5. */
  q_sensor2display = xQueueCreate( 1, sizeof( SensorData_t ) );
  q_sensor2uart    = xQueueCreate( 5, sizeof( SensorData_t ) );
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
  MX_FSMC_Init();
  /* USER CODE BEGIN 2 */
  /* LCD_Init() 不能在 MX_FSMC_Init() 之前调用；实际调用放在 LcdTask 里。 */

  /* ADC1 (PA1) 不在 .ioc 里，初始化在 bsp_adc.c，无 RTOS 调用，调度器前可调。 */
  BSP_ADC_Init();

  /* 以下三个调用属于后续阶段，模块还没有，先注释掉：
   * Param_Load();                // S9：Flash 参数 -> 内存
   * BSP_UART_Init(115200U);      // S6：串口 DMA + 空闲中断
   * BSP_LP_Init();               // S10：RTC 闹钟时钟源 + EXTI17
   */

  if( q_sensor2display != NULL && q_sensor2uart != NULL )
  {
      xTaskCreate( Dht11Task, "dht11", TASK_STACK_DEPTH, NULL, DHT11_TASK_PRIO, &dht11TaskHandle );
      xTaskCreate( LcdTask,   "lcd",   TASK_STACK_DEPTH, NULL, LCD_TASK_PRIO,   &lcdTaskHandle );
      xTaskCreate( UartTask,  "uart",  UART_TASK_STACK_DEPTH, NULL, UART_TASK_PRIO, &uartTaskHandle );

      vTaskStartScheduler();   /* start the scheduler; normally it never
                                * returns */
  }

  /* Reaching this point means the heap was too small or the scheduler
   * failed to start */
  Error_Handler();
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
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

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_ON;
  RCC_OscInitStruct.HSEPredivValue = RCC_HSE_PREDIV_DIV1;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLMUL = RCC_PLL_MUL9;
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

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_2) != HAL_OK)
  {
    Error_Handler();
  }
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
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();
  __HAL_RCC_GPIOG_CLK_ENABLE();
  __HAL_RCC_GPIOD_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(LED1_GPIO_Port, LED1_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOB, GPIO_PIN_0|LED0_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOG, GPIO_PIN_9, GPIO_PIN_SET);

  /*Configure GPIO pins : KEY1_Pin KEY0_Pin */
  GPIO_InitStruct.Pin = KEY1_Pin|KEY0_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_IT_FALLING;
  GPIO_InitStruct.Pull = GPIO_PULLUP;
  HAL_GPIO_Init(GPIOE, &GPIO_InitStruct);

  /*Configure GPIO pin : LED1_Pin */
  GPIO_InitStruct.Pin = LED1_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(LED1_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pin : KEY_UP_Pin */
  GPIO_InitStruct.Pin = KEY_UP_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_IT_RISING;
  GPIO_InitStruct.Pull = GPIO_PULLDOWN;
  HAL_GPIO_Init(KEY_UP_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pins : PB0 LED0_Pin */
  GPIO_InitStruct.Pin = GPIO_PIN_0|LED0_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /*Configure GPIO pin : PG9 */
  GPIO_InitStruct.Pin = GPIO_PIN_9;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_PULLUP;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOG, &GPIO_InitStruct);

  /* EXTI interrupt init*/
  HAL_NVIC_SetPriority(EXTI0_IRQn, 0, 0);
  HAL_NVIC_EnableIRQ(EXTI0_IRQn);

  HAL_NVIC_SetPriority(EXTI3_IRQn, 0, 0);
  HAL_NVIC_EnableIRQ(EXTI3_IRQn);

  HAL_NVIC_SetPriority(EXTI4_IRQn, 0, 0);
  HAL_NVIC_EnableIRQ(EXTI4_IRQn);

/* USER CODE BEGIN MX_GPIO_Init_2 */
  /* 与 S1 一致：把三个 EXTI 优先级降到 6（FreeRTOS 安全档）。 */
  HAL_NVIC_SetPriority(EXTI0_IRQn, 6, 0);
  HAL_NVIC_SetPriority(EXTI3_IRQn, 6, 0);
  HAL_NVIC_SetPriority(EXTI4_IRQn, 6, 0);
/* USER CODE END MX_GPIO_Init_2 */
}

/* FSMC initialization function */
static void MX_FSMC_Init(void)
{

  /* USER CODE BEGIN FSMC_Init 0 */

  /* USER CODE END FSMC_Init 0 */

  FSMC_NORSRAM_TimingTypeDef Timing = {0};

  /* USER CODE BEGIN FSMC_Init 1 */

  /* USER CODE END FSMC_Init 1 */

  /** Perform the SRAM1 memory initialization sequence
  */
  hsram1.Instance = FSMC_NORSRAM_DEVICE;
  hsram1.Extended = FSMC_NORSRAM_EXTENDED_DEVICE;
  /* hsram1.Init */
  hsram1.Init.NSBank = FSMC_NORSRAM_BANK4;
  hsram1.Init.DataAddressMux = FSMC_DATA_ADDRESS_MUX_DISABLE;
  hsram1.Init.MemoryType = FSMC_MEMORY_TYPE_SRAM;
  hsram1.Init.MemoryDataWidth = FSMC_NORSRAM_MEM_BUS_WIDTH_16;
  hsram1.Init.BurstAccessMode = FSMC_BURST_ACCESS_MODE_DISABLE;
  hsram1.Init.WaitSignalPolarity = FSMC_WAIT_SIGNAL_POLARITY_LOW;
  hsram1.Init.WrapMode = FSMC_WRAP_MODE_DISABLE;
  hsram1.Init.WaitSignalActive = FSMC_WAIT_TIMING_BEFORE_WS;
  hsram1.Init.WriteOperation = FSMC_WRITE_OPERATION_ENABLE;
  hsram1.Init.WaitSignal = FSMC_WAIT_SIGNAL_DISABLE;
  hsram1.Init.ExtendedMode = FSMC_EXTENDED_MODE_DISABLE;
  hsram1.Init.AsynchronousWait = FSMC_ASYNCHRONOUS_WAIT_DISABLE;
  hsram1.Init.WriteBurst = FSMC_WRITE_BURST_DISABLE;
  /* Timing */
  Timing.AddressSetupTime = 2;
  Timing.AddressHoldTime = 15;
  Timing.DataSetupTime = 4;
  Timing.BusTurnAroundDuration = 0;
  Timing.CLKDivision = 16;
  Timing.DataLatency = 17;
  Timing.AccessMode = FSMC_ACCESS_MODE_A;
  /* ExtTiming */

  if (HAL_SRAM_Init(&hsram1, &Timing, NULL) != HAL_OK)
  {
    Error_Handler( );
  }

  /** Disconnect NADV
  */

  __HAL_AFIO_FSMCNADV_DISCONNECTED();

  /* USER CODE BEGIN FSMC_Init 2 */

  /* USER CODE END FSMC_Init 2 */
}

/* USER CODE BEGIN 4 */
/* 保留 S1 的按键回调：按键只翻转 LED，方便确认程序还在跑。 */
void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
  if (GPIO_Pin == KEY_UP_Pin)
  {
    HAL_GPIO_TogglePin(LED0_GPIO_Port, LED0_Pin);
  }
  else if ((GPIO_Pin == KEY0_Pin) || (GPIO_Pin == KEY1_Pin))
  {
    HAL_GPIO_TogglePin(LED1_GPIO_Port, LED1_Pin);
  }
}
/* USER CODE END 4 */

/**
  * @brief  Period elapsed callback in non blocking mode
  * @note   This function is called  when TIM1 interrupt took place, inside
  * HAL_TIM_IRQHandler(). It makes a direct call to HAL_IncTick() to increment
  * a global variable "uwTick" used as application time base.
  * @param  htim : TIM handle
  * @retval None
  */
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
  /* USER CODE BEGIN Callback 0 */

  /* USER CODE END Callback 0 */
  if (htim->Instance == TIM1) {
    HAL_IncTick();
  }
  /* USER CODE BEGIN Callback 1 */

  /* USER CODE END Callback 1 */
}

/* FreeRTOS 裁剪后的两个安全钩子：栈溢出 / 堆分配失败时点亮双 LED 并停机。
 * S11 会正式启用并检查；现在留着不影响编译。 */
void vApplicationStackOverflowHook( TaskHandle_t xTask, char *pcTaskName )
{
    ( void ) xTask;
    ( void ) pcTaskName;

    __disable_irq();
    HAL_GPIO_WritePin( LED0_GPIO_Port, LED0_Pin, GPIO_PIN_SET );
    HAL_GPIO_WritePin( LED1_GPIO_Port, LED1_Pin, GPIO_PIN_SET );
    for( ;; ) { }
}

void vApplicationMallocFailedHook( void )
{
    __disable_irq();
    HAL_GPIO_WritePin( LED0_GPIO_Port, LED0_Pin, GPIO_PIN_SET );
    HAL_GPIO_WritePin( LED1_GPIO_Port, LED1_Pin, GPIO_PIN_SET );
    for( ;; ) { }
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

#ifdef  USE_FULL_ASSERT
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
  /* User can add his own implementation to report the file name and line number */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
```

> **敲的时候注意**：`SystemClock_Config()` 与 `MX_FSMC_Init()` 属于 HAL 生成部分，照 S1/S3 已验证过的内容抄，不要改 `MX_FSMC_Init()` 的时序参数（AddressSetup=2、DataSetup=4、AccessMode A）。

---

## S5.3 CMakeLists 检查（本阶段不新增源文件）

`app_shared.h` 是头文件，`main.c` 本来就在 CubeMX 生成的 `cmake/stm32cubemx` 里。确认 S3/S4 的三行还在即可：

```cmake
target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    Core/BSP/lcd.c
    Core/BSP/dht11.c
    Core/BSP/bsp_adc.c
)
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
    Core/BSP
    Core/App
)
```

- `Core/BSP`：`lcd.h` / `dht11.h` / `bsp_adc.h` / `lcdfont.h`
- `Core/App`：`app_shared.h`

**本阶段不要**加入 `bsp_uart_dma.c`、`crc16.c`、`param_storage.c`、`bsp_lowpower.c`、`custom_protocol.c`、`modbus_rtu.c`——那些文件你还没敲，加了会链接失败。

---

## S5.4 编译、烧录

```powershell
cd D:\STM32CubeMX-6.11.1-Win\project\Source_Study
cmake --preset Debug
cmake --build --preset Debug
arm-none-eabi-size build\Debug\Source_Study.elf
arm-none-eabi-objcopy -O binary build\Debug\Source_Study.elf build\Debug\firmware.bin
```

- 编译成功标志：出现 `Linking C executable Source_Study.elf` 和内存占用表。
- 若报 `undefined reference to BSP_UART_Init / Param_Load / BSP_LP_EnterStopSec`：说明 main.c 里那三个调用/头文件没注释干净，回到 S5.2 检查。
- 烧录同 S3/S4；Debug 下载停在 `main` 时**再按一次 F5**。

---

## S5.5 验证清单（全部打勾才算 S5 完成）

- [ ] 上电后 LCD 依次出现：标题 `DHT11 MONITOR`，三行标签，三行读数，`Status: OK ` 或 `Status: ERR `，末行 `OK:n    E:m   `。
- [ ] 每 **2 秒**刷新一次；`OK` 计数递增（读到有效帧）。
- [ ] **转板载电位器**，电压行 `x.xx V` 连续变化（0.00~3.30V）。
- [ ] **用手捂住 DHT11（别碰引脚）**，温度行从 `--.- C` 或初始整数慢慢上升；放开后回落。
- [ ] 拔掉 DHT11：温度/湿度变红色 `--.- C` / `--.- %`，状态变 `Status: ERR `，E 计数加 1，电压行照常刷新。
- [ ] 屏幕**右侧没有乱码碎块**（所有字符串 ≤15 字符）。
- [ ] 调试器看 `g_latest`：字段随采样更新，且只有 `Dht11Task` 在写它。
- [ ] `xQueueOverwrite(q_sensor2display, ...)` 后 LCD 显示的是**最新**值，不是几次前的旧值。
- [ ] LCD 任务优先级最低（2），`Dht11Task`=3、`UartTask`=4。

---

## S5.6 常见坑

| 现象 | 原因 / 处理 |
|---|---|
| **屏幕右侧/底部出现乱码碎块** | 字符串超过 15 字符，FSMC 地址计数器越界**回绕**到左边继续画。`"%2d"` / `"%-4lu"` 是**最小宽度**不是最大宽度，必须 clamp：`okCnt > 9999 ? 9999 : okCnt`；改完用 `len()` 数一遍 |
| 刷新后残留旧数字 | 新字符串比旧的短，背景只擦字符占用的像素。所有读数都用 6 字符、状态用 12 字符、计数用 14 字符，失败写 `--.- C` 而不是空串 |
| 队列里堆了旧数据、显示滞后 | `q_sensor2display` 必须用 `xQueueOverwrite`（深 1），不要用 `xQueueSend`；`q_sensor2uart` 才用深度 5 + 0 超时 |
| 一进 `Dht11Task` 就死机 | `DHT11_Init()` 内部有 `vTaskDelay(1000)`，**必须在任务里调**，不能放在 `main()` 调度器启动前 |
| 屏全白 / 无显示 | `LCD_Init()` 在 `MX_FSMC_Init()` 之前调用了；LCD 任务优先级不当导致初始化被抢占；查 S3 |
| 温湿度恒 ERR | PG9 上拉/供电/采样间隔；本阶段固定 2s 已满足 ≥1s；查 S4 |
| 编译报未定义 `BSP_UART_Init` 等 | S6~S10 的 include 和调用没注释掉；本阶段 main.c 只 include 四个头 |
| `vTaskStartScheduler()` 直接返回进 `Error_Handler()` | 堆不够（S2 的 heap_4 / `configTOTAL_HEAP_SIZE`），或队列创建失败；调 FreeRTOSConfig.h 的堆大小 |
| LCD 一直 `Status: WAIT`、计数不动 | `q_sensor2display` 没收到数据：检查 `xQueueOverwrite` 调用、任务是否创建成功、`g_latest` 是否在更新 |
| 电压行显示 `0.00 V` 不动 | `BSP_ADC_Init()` 忘了在 `main()` 调，或 PA1 被 CubeMX 配成普通 GPIO |

---

## S5.7 这一关你真正学到的东西

1. **队列不是越多越好**：显示只要最新值 → 深度 1 + 覆盖；上报允许排队 → 深度 5 + 非阻塞丢弃；快照单写者 → 不用锁。
2. **定长字符串是 UI 的一部分**：`%2d.%d C` 恒 6 字符、`OK:%-4lu E:%-4lu` 恒 14 字符、失败 `--.- C` 恒 6 字符，配合"字符自带背景色"的字体实现无残留覆盖。
3. **优先级即实时性**：采样 > 显示，保证不丢采样；协议 > 显示，保证命令响应快。
4. **阶段化降级是工程手法**：先用固定 2000ms + `vTaskDelay` 占位，S9/S10 再原样替换，整个系统始终可编译、可验证。

**完成判定**：S5.5 全部打勾 → 回复"下一步"，我展开 **S6：串口 DMA + 空闲中断 + 环形缓冲（`bsp_uart_dma.c`、`ring_buffer.c`、中断优先级）**。
