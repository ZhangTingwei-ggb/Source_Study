# S4：读懂并跑通 DHT11 与 ADC

> 当前工程：`Source_Study`，STM32F103ZET6，内核 72MHz。先完成 S1 的 GPIO、S2 的 FreeRTOS、S3 的 FSMC/LCD。
>
> 本文与当前 S4 源码同步。代码和代码块中的注释使用英文；原理、操作、问题解释使用中文。
>
> 本阶段验收：在调试器里看到温湿度、电位器原始值和毫伏值，并能区分“本次成功”与“保留的旧值”。LCD 只显示 S3 的固定页面；实时刷新和队列留在 S5。

## S4.0 先按这个顺序学

不要一次记住整份驱动。每完成一小步，就解释它的输入、输出，再看下一步。

| 顺序 | 先读什么 | 要能回答的问题 |
|---|---|---|
| 1 | S4.1 的调用顺序 | ADC 初始化为什么在 `main()`，DHT11 初始化为什么在任务里？ |
| 2 | S4.2 的接口约定 | 返回值和指针输出分别传什么？ |
| 3 | S4.3 的 ADC | PA1 的电压怎样变成 `raw`，怎样换成 mV？ |
| 4 | S4.4 的 DHT11 | 周期计数怎样测量高电平，8 位怎样拼成字节？ |
| 5 | S4.5 的任务 | 为什么失败时保留数值，却必须更新状态？ |
| 6 | S4.7 的调试步骤 | 在哪里停断点，观察哪个变量才不会破坏传感器时序？ |

四个 BSP 文件的完整代码在 S4.3 和 S4.4；任务代码在 `Core/Src/main.c`。当前文件已整理好，可先对照阅读，再在单独练习文件中手写函数，不必覆盖已经能构建的工程。

## S4.1 先看“谁先调用谁”

```mermaid
flowchart TD
    A[HAL_Init] --> B[SystemClock_Config: 72MHz]
    B --> C[MX_GPIO_Init / MX_FSMC_Init]
    C --> D[BSP_ADC_Init: ADC1 + PA1 + calibration]
    D --> E[xTaskCreate: check pdPASS]
    E --> F[vTaskStartScheduler]
    F --> G[App_SensorTask]
    F --> H[App_LcdTask]
    F --> I[App_UartTask]
    G --> J[DHT11_Init: wait for startup]
    J --> K[DHT11_Read + BSP_ADC_TryReadRaw]
    K --> L[Update s_sensor_debug]
    L --> M[vTaskDelay: 2000ms]
    M --> K
    H --> N[LCD_Init + draw static labels]
    N --> O[Blink LED0 / delay]
    I --> P[Increment heartbeat / delay]
```

`main()` 先准备资源，再启动调度器。创建任务时只是交给内核一个函数地址，任务体还没有开始执行；调度器启动后，才按优先级运行各任务。

| 函数 | 调用时机 | 原因 |
|---|---|---|
| `BSP_ADC_Init()` | 时钟配置后、任务创建前 | 需要正确的外设时钟；内部不调用 RTOS 延时 |
| `DHT11_Init()` | `App_SensorTask()` 入口，仅一次 | 内部 `vTaskDelay()` 需要已经运行的调度器 |
| `LCD_Init()` | `App_LcdTask()` 入口，仅一次 | 必须先完成 FSMC；由显示任务独占 LCD |
| 采样函数 | 传感器任务循环中 | 一次采样结束后等待 2 秒，避免频繁请求 DHT11 |

**本次 HardFault 的原因就在调用顺序。** 旧代码没调 `BSP_ADC_Init()`，静态 ADC 句柄的 `Instance` 为零。`HAL_ADC_Start()` 会沿这个空指针访问寄存器，可能触发硬故障。修复包含正确初始化；新驱动还在入口检查初始化状态，避免漏调时继续解引用。

## S4.2 接线、命名与 C 语法

### 接线与 CubeMX

| 对象 | 连接/配置 | 核对点 |
|---|---|---|
| DHT11 DATA | PG9，使用 `main.h` 中的 `DHT11_DATA_Pin` / `DHT11_DATA_GPIO_Port` | DATA 上拉到 3.3V；模块已有合适上拉时无需重复加，没有则常用约 4.7kΩ |
| DHT11 VCC / GND | 核对模块支持 3.3V，再按本教程接 3.3V / GND | 不根据“带排线”或“裸器件”猜测供电范围；以实际模块资料为准 |
| 电位器 | PA1 = ADC1_IN1，板载连接以原理图为准 | 旋钮中点应接 PA1；模拟输入范围为 GND 到 VDDA |
| LCD | S3 的 FSMC Bank4，NE4 = PG12 | 当前配置没有用 PG9 作 FSMC 片选 |

PG9 可沿用原 `.ioc` 的 GPIO 配置，驱动运行时会切换成开漏输出/输入上拉。本工程由 BSP 配置 ADC1，不在 CubeMX 再生成另一份 ADC 初始化和 `HAL_ADC_MspInit()`。以后也可以选择完全交给 CubeMX，但同一个外设的初始化应有一个明确负责人。

### 本工程采用的命名规则

C 语言没有唯一强制的函数命名样式，这里选择便于识别模块的一套，并保持声明、定义、调用一致。

| 对象 | 规则 | 例子 |
|---|---|---|
| 应用函数 | `App_` + 动作 | `App_SensorTask()`、`App_DrawStaticScreen()` |
| 驱动函数 | 模块前缀 + 动作 | `DHT11_ReadByte()`、`BSP_ADC_TryReadRaw()` |
| 文件私有函数 | 加 `static` | `static uint8_t DHT11_ReadFrame(...)` |
| 文件私有状态 | `s_` + 小写下划线 | `s_adc_initialized`、`s_cycles_per_us` |
| 参数和局部变量 | 小写下划线，单位写在末尾 | `timeout_us`、`voltage_mv`、`high_cycles` |
| 指针参数 | `p_` + 含义 | `p_data`、`p_raw` |
| 常量宏 | 全大写下划线 | `BSP_ADC_REFERENCE_MV` |
| HAL / FreeRTOS 回调 | 严格使用库规定的名字 | `HAL_ADC_MspInit()`、`vApplicationMallocFailedHook()` |

`DHT11_Data_t` 及 `humi_int` / `temp_int` 等现有公开字段保留，后续 S5 示例能继续使用。CubeMX 的 `SystemClock_Config()`、`MX_GPIO_Init()` 等生成接口也保留其规定写法。

### 读代码前先认识六个写法

| 写法 | 含义 | 在本阶段的用途 |
|---|---|---|
| `uint8_t` / `uint16_t` / `uint32_t` | 无符号 8 / 16 / 32 位整数 | 一字节数据、12 位 ADC 容器、DWT 周期数 |
| `static` 文件变量 | 只在本 `.c` 可见，跨函数调用保留 | 保存是否初始化、上次读数 |
| `&raw` | 取变量地址 | 让被调用函数能写入 `raw` |
| `*p_raw = raw` | 通过地址写入调用方变量 | 成功时交回 ADC 数据 |
| `p_data->temp_int` | 访问指针所指结构体的成员 | 写入温度字段 |
| `value << 1U` / `value \|= 1U` | 向左移位 / 把最低位置 1 | 将收到的位拼成一个字节 |

返回状态和实际读数要分开。ADC 的 `0` 是合法读数，DHT11 的小数字节也可能是 `0`，因此不能用“读到零”表示超时。

## S4.3 先完成 ADC：电压到数字

这条路径没有微秒脉冲，适合先读懂：`初始化 → 启动 → 等转换完成 → 读取 → 停止 → 换算`。

### 文件 1：`Core/BSP/bsp_adc.h`

```c
#ifndef SOURCE_STUDY_BSP_ADC_H
#define SOURCE_STUDY_BSP_ADC_H

#include "stm32f1xx_hal.h"

#define BSP_ADC_REFERENCE_MV  3300U
#define BSP_ADC_MAX_RAW       4095U

/**
 * @brief Initialize and calibrate ADC1 channel 1 on PA1.
 * @note Call after SystemClock_Config() and before creating the sensor task.
 *       Initialization failures enter Error_Handler(). Repeated calls are harmless.
 */
void BSP_ADC_Init(void);

/**
 * @brief Read one software-triggered conversion from the initialized ADC.
 * @param[out] p_raw Updated only when conversion and stop both succeed.
 * @return HAL_OK, HAL_TIMEOUT, HAL_BUSY, or HAL_ERROR.
 * @note Returns HAL_ERROR for NULL or a missing initialization; use one task only.
 */
HAL_StatusTypeDef BSP_ADC_TryReadRaw(uint16_t *p_raw);

/** @brief Read one sample, or return the last successful value on failure. */
uint16_t BSP_ADC_ReadRaw(void);

/** @brief Convert a 12-bit sample (0..4095) to millivolts using the nominal VDDA. */
uint16_t BSP_ADC_ToMillivolt(uint16_t raw);

#endif /* SOURCE_STUDY_BSP_ADC_H */
```

头文件回答“外部能调用什么”。`BSP_ADC_TryReadRaw()` 返回 `HAL_StatusTypeDef`，实际读数通过 `p_raw` 输出；兼容接口 `BSP_ADC_ReadRaw()` 仍返回数值，失败回退上次成功值。

### 文件 2：`Core/BSP/bsp_adc.c`

```c
/** @file bsp_adc.c
 *  @brief Single-task ADC1 polling driver for the potentiometer on PA1.
 */
#include "bsp_adc.h"
#include "main.h"

#define BSP_ADC_CONVERSION_TIMEOUT_MS  10U

static ADC_HandleTypeDef s_adc_handle;
static uint16_t s_last_raw = 0U;
static uint8_t s_adc_initialized = 0U;

/** @brief Override the HAL weak callback; its exact name is part of the HAL API. */
void HAL_ADC_MspInit(ADC_HandleTypeDef *p_adc)
{
    GPIO_InitTypeDef gpio = {0};
    RCC_PeriphCLKInitTypeDef clock = {0};

    if ((p_adc == NULL) || (p_adc->Instance != ADC1))
    {
        return;
    }

    /* APB2 is 72 MHz in this project: 72 / 6 = 12 MHz, below the 14 MHz limit. */
    clock.PeriphClockSelection = RCC_PERIPHCLK_ADC;
    clock.AdcClockSelection = RCC_ADCPCLK2_DIV6;
    if (HAL_RCCEx_PeriphCLKConfig(&clock) != HAL_OK)
    {
        Error_Handler();
        return;
    }

    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_ADC1_CLK_ENABLE();

    gpio.Pin = GPIO_PIN_1;
    gpio.Mode = GPIO_MODE_ANALOG;
    gpio.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOA, &gpio);
}

void BSP_ADC_Init(void)
{
    ADC_ChannelConfTypeDef channel = {0};

    if (s_adc_initialized != 0U)
    {
        return;
    }

    s_adc_handle.Instance = ADC1;
    s_adc_handle.Init.ScanConvMode = ADC_SCAN_DISABLE;
    s_adc_handle.Init.ContinuousConvMode = DISABLE;
    s_adc_handle.Init.DiscontinuousConvMode = DISABLE;
    s_adc_handle.Init.ExternalTrigConv = ADC_SOFTWARE_START;
    s_adc_handle.Init.DataAlign = ADC_DATAALIGN_RIGHT;
    s_adc_handle.Init.NbrOfConversion = 1U;
    if (HAL_ADC_Init(&s_adc_handle) != HAL_OK)
    {
        Error_Handler();
        return;
    }

    channel.Channel = ADC_CHANNEL_1;
    channel.Rank = ADC_REGULAR_RANK_1;
    channel.SamplingTime = ADC_SAMPLETIME_55CYCLES_5;
    if (HAL_ADC_ConfigChannel(&s_adc_handle, &channel) != HAL_OK)
    {
        Error_Handler();
        return;
    }

    if (HAL_ADCEx_Calibration_Start(&s_adc_handle) != HAL_OK)
    {
        Error_Handler();
        return;
    }

    s_adc_initialized = 1U;
}

HAL_StatusTypeDef BSP_ADC_TryReadRaw(uint16_t *p_raw)
{
    HAL_StatusTypeDef status;
    HAL_StatusTypeDef stop_status;
    uint16_t raw = 0U;

    /* Guard the handle before HAL can dereference its Instance pointer. */
    if ((p_raw == NULL) || (s_adc_initialized == 0U))
    {
        return HAL_ERROR;
    }

    status = HAL_ADC_Start(&s_adc_handle);
    if (status != HAL_OK)
    {
        return status;
    }

    status = HAL_ADC_PollForConversion(&s_adc_handle, BSP_ADC_CONVERSION_TIMEOUT_MS);
    if (status == HAL_OK)
    {
        raw = (uint16_t)HAL_ADC_GetValue(&s_adc_handle);
    }

    /* Stop even after a polling timeout, but keep the first failure status. */
    stop_status = HAL_ADC_Stop(&s_adc_handle);
    if (status != HAL_OK)
    {
        return status;
    }
    if (stop_status != HAL_OK)
    {
        return stop_status;
    }

    s_last_raw = raw;
    *p_raw = raw;
    return HAL_OK;
}

uint16_t BSP_ADC_ReadRaw(void)
{
    uint16_t raw;

    if (BSP_ADC_TryReadRaw(&raw) == HAL_OK)
    {
        return raw;
    }

    return s_last_raw;
}

uint16_t BSP_ADC_ToMillivolt(uint16_t raw)
{
    /* The 32-bit intermediate avoids overflow in the multiplication. */
    return (uint16_t)(((uint32_t)raw * BSP_ADC_REFERENCE_MV) / BSP_ADC_MAX_RAW);
}
```

### ADC 每个函数在做什么

| 函数 | 输入 | 输出/副作用 | 重点 |
|---|---|---|---|
| `HAL_ADC_MspInit()` | HAL 传进来的 ADC 句柄 | 配 ADC 时钟、开 GPIOA/ADC1、设 PA1 模拟模式 | HAL 的回调名称必须完全一致；判断是“不是 ADC1 才退出” |
| `BSP_ADC_Init()` | 无 | 配单通道、单次软件触发并校准 | 最后才置初始化标记；任一步失败都进入错误处理 |
| `BSP_ADC_TryReadRaw()` | `raw` 的地址 | 状态返回值；成功时写 `*p_raw` | 失败不覆盖旧值；轮询失败也停止本次转换 |
| `BSP_ADC_ReadRaw()` | 无 | 新读数或缓存值 | 保留给原教程接口，无法独立表达本次是否成功 |
| `BSP_ADC_ToMillivolt()` | 0～4095 的 `raw` | 0～3300 的毫伏整数 | 这是纯计算函数，不访问 ADC 硬件 |

`HAL_ADC_Init()` 在首次初始化时调用 `HAL_ADC_MspInit()`，应用无需再手工调用一次 MSP 回调。`Msp` 是 HAL 的固定名称，不是可以随意变更大小写的局部变量。

初始化里的几个选项可以直接读成一句话：**不扫描多个通道、不自动连续采样、不分组间断采样；每次由软件发起 PA1 的一次采样，结果右对齐。** `55CYCLES_5` 是采样保持时间，单位为 ADC 时钟周期，不是 55.5ms。

换算只需理解比例：12 位 ADC 有 4096 个码值，范围 0～4095；本例按满量程 4095 对应 3300mV 估算。

```text
raw = 0       ->    0 mV
raw = 2048    -> 1650 mV (integer division)
raw = 4095    -> 3300 mV
```

先转为 `uint32_t` 再相乘，避免在较小整数容器中截断。3300 是名义 VDDA；板上实际 VDDA、ADC 误差、接线都会影响精度，电位器示例不做精密测量标定。

**检查理解：** 如果一次轮询超时，`raw` 的旧值保留，`adc_status` 是 `HAL_TIMEOUT`；不能只看 `raw` 判断本次采样成功。

## S4.4 再完成 DHT11：脉冲到字节

### 先看完整的一帧

```text
Host start:     DATA low >= 18 ms (we request 20 ms plus one tick)
Host release:   input with pull-up; short wait
Sensor reply:   low about 80 us -> high about 80 us -> first data low
Each data bit:  low about 50 us -> high about 27 us (0) or 70 us (1)
Frame:          humidity int | humidity fraction | temperature int | temperature fraction | checksum
Sensor finish:  short low -> bus released high
```

低电平是每个位的起点，**高电平的长度决定是 0 还是 1**。阈值取 40µs，介于两类高电平宽度之间。响应阶段不是数据位，必须先等完整的低→高→低，再接收 40 位。

主机发起时用开漏输出拉低；释放时切为输入上拉。开漏输出写 1 表示不主动拉高，传感器拉低时不会与推挽高电平争用。当前驱动在空闲和失败后都保持输入释放状态。

### 文件 3：`Core/BSP/dht11.h`

```c
#ifndef SOURCE_STUDY_DHT11_H
#define SOURCE_STUDY_DHT11_H

#include <stdint.h>

/** @brief Raw humidity and temperature bytes from a verified DHT11 frame. */
typedef struct
{
    uint8_t humi_int;  /**< Relative humidity, integer part in percent. */
    uint8_t humi_dec;  /**< Raw humidity fractional byte. */
    uint8_t temp_int;  /**< Temperature integer byte. */
    uint8_t temp_dec;  /**< Raw temperature fractional byte. */
    uint8_t valid;     /**< One after a successful read; unchanged on failure. */
} DHT11_Data_t;

/**
 * @brief Enable GPIOG and DWT, release PG9, and wait for sensor startup.
 * @note Call once from a running task after SystemClock_Config().
 *       This function uses vTaskDelay() and must not run before the scheduler.
 */
void DHT11_Init(void);

/**
 * @brief Receive and verify one complete DHT11 frame.
 * @param[out] p_data Updated only after all edges and the checksum are valid.
 * @return One on success; zero on invalid arguments, missing init, or bad data.
 * @note Use one task only, with at least one second between requests.
 *       This application waits two seconds after each attempt.
 *       Reception masks interrupts allowed to call FreeRTOS for a few ms.
 */
uint8_t DHT11_Read(DHT11_Data_t *p_data);

#endif /* SOURCE_STUDY_DHT11_H */
```

小数字段保留传感器原始字节，不在驱动里假设所有兼容模块都提供同样精度。本阶段先观察整数；不要据此把 DHT11 当作高精度温湿度计。

### 文件 4：`Core/BSP/dht11.c`

```c
/** @file dht11.c
 *  @brief Single-task DHT11 driver using the Cortex-M3 DWT cycle counter.
 */
#include "dht11.h"

#include "main.h"
#include "FreeRTOS.h"
#include "task.h"

#define DHT11_STARTUP_MS           1000U
#define DHT11_START_LOW_MS         20U
#define DHT11_RELEASE_US           20U
#define DHT11_RESPONSE_TIMEOUT_US  120U
#define DHT11_BIT_TIMEOUT_US       100U
#define DHT11_BIT_ONE_MIN_US       40U
#define DHT11_FRAME_SIZE           5U
#define DHT11_BITS_PER_BYTE        8U

static uint32_t s_cycles_per_us = 0U;
static uint8_t s_dht11_initialized = 0U;

/** @brief Enable the 32-bit cycle counter without resetting an active counter. */
static void DHT11_EnableCycleCounter(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;

    if ((DWT->CTRL & DWT_CTRL_CYCCNTENA_Msk) == 0U)
    {
        DWT->CYCCNT = 0U;
        DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    }
}

/** @brief Busy-wait for a short interval; unsigned subtraction handles wrap. */
static void DHT11_DelayUs(uint32_t delay_us)
{
    uint32_t start_cycles = DWT->CYCCNT;
    uint32_t delay_cycles = delay_us * s_cycles_per_us;

    while ((uint32_t)(DWT->CYCCNT - start_cycles) < delay_cycles)
    {
        /* Only short protocol intervals belong in this busy loop. */
    }
}

/** @brief Configure open-drain output so a released bus is never driven high. */
static void DHT11_ConfigureOutput(void)
{
    GPIO_InitTypeDef gpio = {0};

    gpio.Pin = DHT11_DATA_Pin;
    gpio.Mode = GPIO_MODE_OUTPUT_OD;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init(DHT11_DATA_GPIO_Port, &gpio);
}

/** @brief Release PG9 as an input; an external pull-up supplies the idle level. */
static void DHT11_ReleaseBus(void)
{
    GPIO_InitTypeDef gpio = {0};

    HAL_GPIO_WritePin(DHT11_DATA_GPIO_Port, DHT11_DATA_Pin, GPIO_PIN_SET);
    gpio.Pin = DHT11_DATA_Pin;
    gpio.Mode = GPIO_MODE_INPUT;
    gpio.Pull = GPIO_PULLUP;
    HAL_GPIO_Init(DHT11_DATA_GPIO_Port, &gpio);
}

/** @return One if the requested level is reached; zero if the wait times out. */
static uint8_t DHT11_WaitForLevel(GPIO_PinState level, uint32_t timeout_us)
{
    uint32_t start_cycles = DWT->CYCCNT;
    uint32_t timeout_cycles = timeout_us * s_cycles_per_us;

    while (HAL_GPIO_ReadPin(DHT11_DATA_GPIO_Port, DHT11_DATA_Pin) != level)
    {
        if ((uint32_t)(DWT->CYCCNT - start_cycles) >= timeout_cycles)
        {
            return 0U;
        }
    }

    return 1U;
}

/**
 * @brief Read eight MSB-first bits, starting in the first bit's low phase.
 * @param[out] p_byte Written only after all eight bits arrive.
 * @return One on success; zero on a missing rising or falling edge.
 */
static uint8_t DHT11_ReadByte(uint8_t *p_byte)
{
    uint8_t value = 0U;

    for (uint8_t bit_index = 0U; bit_index < DHT11_BITS_PER_BYTE; ++bit_index)
    {
        uint32_t high_start_cycles;
        uint32_t high_cycles;

        if (DHT11_WaitForLevel(GPIO_PIN_SET, DHT11_BIT_TIMEOUT_US) == 0U)
        {
            return 0U;
        }
        high_start_cycles = DWT->CYCCNT;

        if (DHT11_WaitForLevel(GPIO_PIN_RESET, DHT11_BIT_TIMEOUT_US) == 0U)
        {
            return 0U;
        }
        high_cycles = (uint32_t)(DWT->CYCCNT - high_start_cycles);

        value = (uint8_t)(value << 1U);
        if (high_cycles > (DHT11_BIT_ONE_MIN_US * s_cycles_per_us))
        {
            value |= 0x01U;
        }
    }

    *p_byte = value;
    return 1U;
}

/** @brief Receive the response, five bytes, and the final bus release. */
static uint8_t DHT11_ReadFrame(uint8_t *p_frame)
{
    /* Response: approximately 80 us low, then 80 us high, then data starts low. */
    if ((DHT11_WaitForLevel(GPIO_PIN_RESET, DHT11_RESPONSE_TIMEOUT_US) == 0U) ||
        (DHT11_WaitForLevel(GPIO_PIN_SET, DHT11_RESPONSE_TIMEOUT_US) == 0U) ||
        (DHT11_WaitForLevel(GPIO_PIN_RESET, DHT11_RESPONSE_TIMEOUT_US) == 0U))
    {
        return 0U;
    }

    for (uint8_t byte_index = 0U; byte_index < DHT11_FRAME_SIZE; ++byte_index)
    {
        if (DHT11_ReadByte(&p_frame[byte_index]) == 0U)
        {
            return 0U;
        }
    }

    /* The sensor ends its last bit with a low pulse before releasing DATA. */
    return DHT11_WaitForLevel(GPIO_PIN_SET, DHT11_BIT_TIMEOUT_US);
}

void DHT11_Init(void)
{
    if (xTaskGetSchedulerState() != taskSCHEDULER_RUNNING)
    {
        Error_Handler();
        return;
    }

    if (s_dht11_initialized != 0U)
    {
        return;
    }

    __HAL_RCC_GPIOG_CLK_ENABLE();
    s_cycles_per_us = SystemCoreClock / 1000000U;
    if (s_cycles_per_us == 0U)
    {
        Error_Handler();
        return;
    }

    DHT11_EnableCycleCounter();
    DHT11_ReleaseBus();

    /* One extra tick prevents a phase-dependent delay shorter than one second. */
    vTaskDelay(pdMS_TO_TICKS(DHT11_STARTUP_MS) + 1U);
    s_dht11_initialized = 1U;
}

uint8_t DHT11_Read(DHT11_Data_t *p_data)
{
    uint8_t frame[DHT11_FRAME_SIZE] = {0};
    uint8_t frame_received;
    uint8_t checksum;

    if ((p_data == NULL) || (s_dht11_initialized == 0U) ||
        (xTaskGetSchedulerState() != taskSCHEDULER_RUNNING))
    {
        return 0U;
    }

    DHT11_ConfigureOutput();
    HAL_GPIO_WritePin(DHT11_DATA_GPIO_Port, DHT11_DATA_Pin, GPIO_PIN_RESET);
    vTaskDelay(pdMS_TO_TICKS(DHT11_START_LOW_MS) + 1U);

    /* Protect the release edge as well as reception. Higher-urgency IRQs remain enabled. */
    taskENTER_CRITICAL();
    DHT11_ReleaseBus();
    DHT11_DelayUs(DHT11_RELEASE_US);
    frame_received = DHT11_ReadFrame(frame);
    DHT11_ReleaseBus();
    taskEXIT_CRITICAL();

    /* Every receive path above shares the same bus and critical-section cleanup. */
    if (frame_received == 0U)
    {
        return 0U;
    }

    checksum = (uint8_t)(frame[0] + frame[1] + frame[2] + frame[3]);
    if (checksum != frame[4])
    {
        return 0U;
    }

    p_data->humi_int = frame[0];
    p_data->humi_dec = frame[1];
    p_data->temp_int = frame[2];
    p_data->temp_dec = frame[3];
    p_data->valid = 1U;
    return 1U;
}
```

### 按函数依赖理解，而不是背行号

**1. `DHT11_EnableCycleCounter()`：先准备一把“尺子”。** `CoreDebug->DEMCR` 的 `TRCENA` 位允许使用跟踪功能；`DWT->CTRL` 的 `CYCCNTENA` 位开启周期计数。本芯片的 `CYCCNT` 是 32 位，72MHz 下 1µs 约 72 个周期。若计数器已经在运行就不清零，减少对其他计时使用者的影响。

**2. `DHT11_DelayUs()`：用“走过的距离”判断经过多久。** 比较 `现在周期数 - 起点周期数` 是否达到 `delay_us × 72`。无符号减法按 32 位回绕，短等待可以跨越计数器溢出；72MHz 时整圈约 59.65 秒。本例只等几十微秒，不能把这个函数直接用于任意长延时。

**3. `DHT11_WaitForLevel()`：等电平，但不能死等。** 电平到了就返回 1，超时返回 0。阈值先换成周期数，循环内只做读电平和差值比较。所有调用都检查返回值；传感器断开后也能结束本次读取。

**4. `DHT11_ReadByte()`：8 次“等上升沿→记录起点→等下降沿→比较宽度”。** 它的前提是总线已经处在数据位低电平。第一次由响应结束保证；以后由前一位的下降沿保证。`*p_byte` 只在完整 8 位后写入，所以合法的 `0x00` 和超时不会混淆。

```text
Receive bits: 1, 0, 1 ... (most significant bit first)
Start:        00000000
After 1:      00000001
After 0:      00000010
After 1:      00000101
After 8 bits: one complete byte
```

按周期数直接比较阈值，省掉收位循环中的“除以每微秒周期数”。这个优化不会让软件免受中断影响；只要 CPU 被抢占过久，仍可能错过边沿。

**5. `DHT11_ReadFrame()`：先等响应，再收 5 字节。** `||` 从左到右短路求值，某次等待失败就直接返回；后面的等待不会继续执行。最后还确认传感器释放总线。

**6. `DHT11_Init()`：只初始化一次，并让任务等待上电稳定。** 检查调度器状态可以把错误调用位置明确暴露出来；不会在调度器启动前调用 `vTaskDelay()`。当前节拍 1ms，`pdMS_TO_TICKS(1000U) + 1U` 给相位取整留一个节拍余量。

**7. `DHT11_Read()`：发请求、接收、清理、校验、交付。** 起始低电平用 20ms 加一个节拍，超过至少约 18ms 的要求。低电平期间允许其他任务运行；释放边沿前再进入临界区。`DHT11_ReadFrame()` 无论成功失败都返回这一层，然后统一释放引脚、退出临界区，最后才判断成功与否。

校验示例：湿度 55、温度 24、小数字节均为 0，前四字节是 `[55, 0, 24, 0]`，校验字节应是 79。实际计算取和的低 8 位。校验和不能保证检测所有数据错误，因此还要检查每次边沿等待是否超时。

### 临界区到底屏蔽了什么

本工程 `configMAX_SYSCALL_INTERRUPT_PRIORITY = 0x50`，对应逻辑优先级 5。`taskENTER_CRITICAL()` 通过 BASEPRI 屏蔽优先级数值 5～15 的中断并阻止任务切换；0～4 仍可抢占，NMI/HardFault 也不会被它屏蔽。

当前 TIM1 的 HAL 节拍中断和 SysTick 都会在接收期间被推迟。挂起位不会为每个错过的节拍排队，因此这几毫秒内的软件时基可能少计。这里是便于学习的单总线轮询实现，适合当前低采样频率练习；将来若有严格实时任务，应改为硬件定时器捕获等方式。

临界区也不等于互斥锁：起始的 20ms 允许调度，所以驱动约定**只有一个任务访问 DHT11**。不要新增另一个任务同时调用它。

**检查理解：** 失败返回时，调用方 `dht` 保留上次数据，包括旧的 `valid=1`；判断本次请求必须看 `DHT11_Read()` 的返回值。

## S4.5 `main.c`：让三个任务各有职责

完整应用代码见 [main.c](../Core/Src/main.c)。手写内容放在 CubeMX 的 `USER CODE` 区域：

| 区域 | 放什么 | 为什么 |
|---|---|---|
| `Includes` | 驱动和 RTOS 头文件 | 让编译器看到接口 |
| `PTD` | `App_SensorDebug_t` | 定义调试观察的数据结构 |
| `PD` | 栈大小、优先级、周期宏 | 参数集中，能看见单位 |
| `PV` | `s_sensor_debug`、心跳计数 | 调试器可持续观察 |
| `PFP` | `static` 函数声明，末尾有分号 | 告诉编译器后面有哪些函数 |
| `0` | 任务和绘制函数的定义 | 定义有函数体，和声明分开 |
| `2` | 初始化、创建任务、启动调度器 | 明确运行前置条件 |
| `4` | 按键回调、FreeRTOS 错误钩子 | 库调用应用提供的函数 |

### 任务的输入、工作和等待

| 函数 | 当前工作 | 每轮等待 | 优先级 |
|---|---|---|---|
| `App_SensorTask()` | DHT11 + ADC，更新调试变量 | 采样完成后 2000ms | 3 |
| `App_LcdTask()` | 初始化并画一次固定页面，LED0 心跳 | 1000ms | 2 |
| `App_UartTask()` | 只累计调试心跳，保留 S2 的第三任务 | 2000ms | 4 |

优先级越高，只有在就绪时才越先运行；`App_UartTask()` 大部分时间在阻塞，不会一直占用 CPU。`vTaskDelay(2000ms)` 是从调用时刻开始阻塞，实际两次采样开始之间包含采样耗时，不是精确 2000ms 定时器。

任务原型是 `void Function(void *p_argument)`。`(void)p_argument;` 表示暂时不用这个参数，避免警告。每个任务只保留一个无限循环，任务函数不能正常返回。

### 当前采样循环的核心

```c
uint8_t dht_ok = DHT11_Read(&dht);
HAL_StatusTypeDef adc_status = BSP_ADC_TryReadRaw(&raw);

if (adc_status == HAL_OK)
{
    voltage_mv = BSP_ADC_ToMillivolt(raw);
}

/* Keep old values on failure; always record this attempt's status. */
s_sensor_debug.dht = dht;
s_sensor_debug.dht_ok = dht_ok;
s_sensor_debug.adc_raw = raw;
s_sensor_debug.voltage_mv = voltage_mv;
s_sensor_debug.adc_status = adc_status;
```

这是核心片段，完整任务还会递增总采样数和两个错误计数；不要把片段再粘贴到完整任务后面，形成重复定义。

`s_sensor_debug` 加 `volatile`，用于保证调试观察需要的内存读写确实存在。它由采样任务独写，当前由调试器暂停后查看。**`volatile` 不保证整份结构体读写原子性，也不负责多任务同步。** S5 再学习通过队列传递完整的数据包。

### 创建任务时也要检查失败

```c
if (xTaskCreate(App_SensorTask, "sensor", APP_TASK_STACK_WORDS, NULL,
                APP_SENSOR_TASK_PRIORITY, NULL) != pdPASS)
{
    Error_Handler();
}
```

`APP_TASK_STACK_WORDS = 256` 的单位是 `StackType_t`，Cortex-M3 上是 4 字节，所以每个应用任务预留 1024 字节栈。堆还要容纳任务控制块和空闲任务，不能只把三个栈相加。

`vTaskStartScheduler()` 成功后不正常返回。如果返回，就进入 `Error_Handler()`，避免用原来的灯闪循环掩盖调度器没启动的事实。堆分配和栈溢出钩子也进入同一个错误处理位置，点亮两个 LED 后停止。

## S4.6 CMake：文件存在还不等于参与编译

在根 `CMakeLists.txt` 中，这些项当前已经配置好，核对即可，不要重复添加：

```cmake
target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    # Board drivers and the HAL ADC implementation.
    Core/BSP/lcd.c
    Core/BSP/dht11.c
    Core/BSP/bsp_adc.c
    Drivers/STM32F1xx_HAL_Driver/Src/stm32f1xx_hal_adc.c
    Drivers/STM32F1xx_HAL_Driver/Src/stm32f1xx_hal_adc_ex.c
)

target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
    Core/BSP
)

target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE
    HAL_ADC_MODULE_ENABLED
)
```

| 配置 | 解决什么 | 漏配的典型表现 |
|---|---|---|
| `target_sources` | 哪些 `.c` 编译为目标文件 | 函数有声明，链接时找不到实现 |
| `target_include_directories` | `#include` 到哪些目录找头文件 | `dht11.h: No such file or directory` |
| `HAL_ADC_MODULE_ENABLED` | HAL 配置头引入 ADC 声明，HAL 源码编译实现 | ADC 类型未定义或函数缺失 |

`stm32f1xx_hal_conf.h` 里该宏仍可显示为注释，因为根 CMake 用 `-DHAL_ADC_MODULE_ENABLED` 给整个固件目标启用它。这是本工程选择的开关位置，无需在两个地方重复维护。

根 CMake 使用 `project(... LANGUAGES C ASM)` 启用语言；CubeMX 的生成目录 `cmake/stm32cubemx/` 继续管理 HAL/GPIO/FSMC 的生成文件。

## S4.7 编译、烧录、观察

### 第一步：编译

在配置好 CMake、Ninja、ARM GCC 的 VS Code 终端中运行：

```powershell
cmake --preset Debug
cmake --build --preset Debug
```

若系统终端提示命令不存在，说明该终端 PATH 没有开发工具，不是 C 源码错误。可在 STM32 扩展环境中使用构建按钮。产物为 `build/Debug/Source_Study.elf`，Debug 使用低优化和调试符号。

### 第二步：烧录新 ELF

使用当前 `.vscode/launch.json` 的 ST-Link 配置按 F5。首次停在 `main()` 是正常入口断点，再按 F5 继续。修改后必须重新构建、下载，才能验证新代码；仅在旧的 HardFault 循环中继续运行不会重新初始化硬件。

### 第三步：只在采样完成后停

在 `App_SensorTask()` 末尾的 `vTaskDelay(pdMS_TO_TICKS(APP_SENSOR_INTERVAL_MS));` 这一行打断点。停下时本轮的 DHT11、ADC 和调试状态都已更新。

在 Watch 中添加：

```text
s_sensor_debug
s_uart_heartbeat_count
SystemCoreClock
s_cycles_per_us
s_adc_handle.Instance
```

两个不同文件的私有变量若无法直接定位，可在 GDB 中用文件限定表达式，如 `'dht11.c'::s_cycles_per_us`，或在对应函数栈帧查看。不要在 `DHT11_WaitForLevel()` / `DHT11_ReadByte()` 里打断点或逐行单步，传感器不会随 MCU 暂停发送。

| 观察字段 | 正常期望 | 失败时怎样看 |
|---|---|---|
| `dht_ok` | 1 | 0 表示本次失败，即使 `dht.valid` 仍是 1 |
| `dht.temp_int` / `dht.humi_int` | 随环境缓慢变化的合理值 | 保留上次成功值 |
| `adc_status` | `HAL_OK`，数值 0 | 1=ERROR，2=BUSY，3=TIMEOUT |
| `adc_raw` | 随电位器变化，范围 0～4095 | 失败保持旧值 |
| `voltage_mv` | 约 0～3300mV | 与成功的 `raw` 对应，失败保持旧值 |
| `sample_count` | 每完成一轮加 1 | 说明任务仍在运行 |
| `dht_error_count` / `adc_error_count` | 稳定连接下应少增长 | 用于观察失败频率 |
| `SystemCoreClock` / `s_cycles_per_us` | 72000000 / 72 | 不符就先核对系统时钟 |
| `s_adc_handle.Instance` | ADC1，地址 `0x40012400` | 为零说明没有正确完成初始化 |

暂停期间数字不会更新；继续运行至少一轮，再看变化。屏幕当前应稳定显示固定标签和占位符；按 KEY_UP 仍可手动切换背光，UART 占位任务不再自动切背光。

## S4.8 验证清单与排错顺序

- [ ] 重新构建并下载后，能进入 `App_SensorTask()` 循环，不进入 HardFault。
- [ ] `adc_status == HAL_OK`，转电位器，`adc_raw` 和 `voltage_mv` 都变化。
- [ ] DHT11 接线正确时 `dht_ok == 1`，整数温湿度合理。
- [ ] 用手靠近传感器外壳十几秒，读数缓慢变化，不触碰引脚造成短路。
- [ ] 断电后调整为“传感器无响应”的测试接线，再上电；`dht_ok == 0`、错误计数增长，ADC 和其他任务仍能运行。
- [ ] LCD 页面可见，背光不被占位任务反复切换；当前不要求实时显示采样值。
- [ ] 能解释本次失败为何不覆盖旧值，以及为何仍要读取状态。

### 按现象找最先要查的地方

| 现象 | 先查什么 | 原因 |
|---|---|---|
| `undefined reference to BSP_ADC_ToMillivolt` | 定义、声明、调用是否完全同名 | 之前的 `YoMillivolt` 不等于 `ToMillivolt` |
| 同时出现 `Unknown destination type (ARM/Thumb)` | 先处理同一链接输出中的未定义函数 | 当前案例是缺函数实现引发的连带报错，不能只凭它改指令集选项 |
| 在 ADC 启动附近硬故障 | ADC 是否初始化、句柄 `Instance`、调用栈 | 旧版本曾沿空 `Instance` 访问寄存器 |
| ADC 初始化进 `Error_Handler` | 各 HAL 调用返回值、MSP 回调断点 | 错误现在会被明确暴露，不会静默继续 |
| ADC 为 0、TIMEOUT 或不随旋钮变 | `HAL_ADC_MspInit` 名字/条件、PA1、时钟、板载跳线 | 名字错不会覆盖弱回调；条件写反会跳过 ADC1 |
| DHT11 一直失败 | PG9、共地、模块供电要求、上拉、采样间隔 | 软件通过构建不代表传感器已经连接正确 |
| 校验频繁失败 | 是否在收位中暂停；高优先级 IRQ；线路上升沿 | DWT 继续计数也不能补回软件错过的边沿 |
| LCD 亮但没字 | FSMC 配置与 `LCD_Init()` 的调用顺序 | 背光和显示控制器是两条不同路径 |
| 两个 LED 亮并停住 | 当前停在 Error_Handler 还是 FreeRTOS 断言 | 先看调用栈，不要直接增大所有栈/堆 |
| 链接警告 `LOAD segment with RWX permissions` | 确认构建退出状态及链接脚本 | 当前保留的脚本产生段权限警告；它本身不能说明某次 HardFault 的原因 |

### 如果仍停在 `HardFault_Handler()`

处理函数的死循环是 CPU 出错后的落点。先暂停并查看调用栈、SCB 故障寄存器；不要删除这个循环来“解决”故障。

Watch/GDB 可观察：

```text
SCB->CFSR
SCB->HFSR
SCB->BFAR
SCB->MMFAR
```

只有 `CFSR` 的对应地址有效位（BFARVALID/MMARVALID）置位时，才把 BFAR/MMFAR 当作本次有效地址。调用栈若能回溯到 ADC 或其他函数，就在那条路径继续检查。无法回溯时，再学习根据异常入口 LR 的 EXC_RETURN 选择 MSP/PSP、读取异常压栈 PC；不要把已经进入普通 C 函数后的当前 SP 直接当作原始异常栈。

## S4.9 这次整理改了什么

| 旧写法/行为 | 当前实现 | 你需要记住的原因 |
|---|---|---|
| 任务未按模块表达职责 | `App_SensorTask` / `App_LcdTask` / `App_UartTask` | 应用和驱动易区分，后续章节沿用同名接口 |
| `ReadByte()` 返回数据，0 也当超时 | `DHT11_ReadByte(uint8_t *p_byte)` 返回状态 | 0 是合法数据，状态应独立传递 |
| 等高电平结束不检查超时 | 所有边沿等待都检查 | 不依赖校验和“碰巧”过滤失败 |
| 先释放总线，后进入临界区 | 释放前进入，接收后统一退出 | 减少释放到响应之间被抢占的窗口 |
| 推挽高电平后恢复输出 | 开漏拉低、输入释放 | 主机不主动驱动高电平与传感器争用 |
| `usTicks`、局部命名混用 | `s_cycles_per_us`，单位明确 | 读代码时可以检查单位是否匹配 |
| ADC 漏初始化/错误回调名/条件相反 | 初始化顺序、回调与条件统一修复 | HAL 会访问句柄对应的硬件寄存器 |
| 只返回 `raw`，看不出失败 | 新增 `BSP_ADC_TryReadRaw()` | 主循环能记录本次状态和错误计数 |
| 未检查 HAL 与任务创建返回值 | 检查失败并停止启动 | 首个错误更容易定位 |
| LCD 未初始化就画字，UART 切背光 | LCD 任务初始化一次并画固定页 | 恢复 S3 的显示，不干扰当前采样练习 |

源码中所有这些位置已修改。旧文档末尾那份“尚未创建 ADC 文件”的历史清单已被本节替代，不再是待办事项。

## S4.10 自己讲一遍，再进入 S5

合上源码，试着回答：

1. `HAL_ADC_MspInit()` 是谁调用的？为什么 `Instance != ADC1` 才退出？
2. `BSP_ADC_TryReadRaw(&raw)` 的返回值和 `raw` 分别表示什么？
3. DWT 在 72MHz 下为什么乘 72？计数回绕时为什么用无符号差值？
4. 为什么 20ms 用任务延时，几十微秒用 DWT？
5. `DHT11_ReadByte()` 为什么需要一个输出指针？
6. 为什么一次失败后 `dht.valid` 可能仍是 1？
7. 为什么“只有一个任务写”加 `volatile`，仍不能自动让其他任务原子地读取整个结构体？

只要能把这些问题和板上现象对应起来，就可以继续 [S5：三任务数据管道与 UI](LEARN_S5_三任务.md)。S5 会替换应用层任务，把调试观察转换为完整数据包和队列传递；本阶段的公开驱动接口继续可用。

维护驱动时可选运行 [S4 驱动回归验证](../Tests/README.md)。它执行本工程 ELF 的 ARM 指令并模拟电平和 HAL 返回值，检查正常/超时/错误路径；真实板上时序仍按本章清单验证。
