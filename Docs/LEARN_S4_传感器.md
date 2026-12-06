# S4　DHT11 + ADC 采样（DWT 微秒延时）

> **依赖阶段**：S0 + S1 已完成，**S2（FreeRTOS 三任务）必须已完成**（`DHT11_Init()` 内部有 `vTaskDelay()`，只能在任务里调）；S3 建议先做（S5 会把读数画到屏上）。
> **目标**：读到 DHT11 的温湿度 5 字节帧（含校验），读到板载电位器的 ADC 毫伏值；能用调试器看到真实数字随手捂/旋旋钮变化。
> **对照答案**：原工程 `Source/Core/BSP/dht11.h`、`dht11.c`、`bsp_adc.h`、`bsp_adc.c`（只读，不要改原工程）。

---

## S4.0 这一关要解决的两个问题

1. **DHT11 是单总线、µs 级时序**：`HAL_Delay()` 最小 1ms，根本分不清 26µs 的"0"和 70µs 的"1"。必须用 Cortex-M3 内置的 **DWT 周期计数器**做微秒延时。
2. **板载电位器没有出现在 CubeMX 里**：ADC1(PA1) 和 USART1/DMA 是**故意不放进 `.ioc`** 的，初始化代码写在 BSP 里，这样 CubeMX 重新生成工程不会把它们冲掉。

---

## S4.1 硬件接线

| 对象 | 接法 | 说明 |
|---|---|---|
| DHT11 模块 VCC | 板载 **3.3V** | 你用的是**带排线的模块**（已焊 4.7K 上拉、已带稳压），接 3.3V 即可；若是**裸传感器**也必须 3.3V，别接 5V |
| DHT11 模块 DATA | **PG9** | 单总线；模块已带 4.7K 上拉到 3.3V，不用自己再焊 |
| DHT11 模块 GND | GND | 共地 |
| 板载电位器 | **PA1 = ADC1_IN1** | 板载，不用接线；转旋钮改变电压，参考电压 3.3V |
| LCD | 已在 S3 插好 | 本阶段验证用调试器，S5 才把数据显示到屏上 |

> 精英板 V2 的 PG9 没有复用给 FSMC 或其他外设，可放心当普通 IO 用。

---

## S4.2 CubeMX 配置（PG9 怎么配？）

**结论：PG9 保持 S1 的配置就行——`GPIO_Output`、`Pull-up`、User Label `DHT11_DATA`，不要改。**

原因是 `dht11.c` 在运行时**自己切换引脚模式**：

- 主机发起始信号时调 `PinMode_Output()`：`GPIO_MODE_OUTPUT_PP` + `GPIO_NOPULL`，拉低 ≥18ms；
- 释放总线后调 `PinMode_Input()`：`GPIO_MODE_INPUT` + `GPIO_PULLUP`，等传感器回 40 位数据；
- 读完后又调 `PinMode_Output()` 并置高，让总线回到空闲态。

所以 CubeMX 里把它配成输出还是输入，都会被 BSP 的 `HAL_GPIO_Init()` 覆盖。**按 S1 原样保留输出即可**（上电后 `MX_GPIO_Init()` 会把它拉高，正好是空闲电平）。

注意两点：

1. **PG9 不需要开漏（Open Drain）**。代码用的是推挽输出 + 输入上拉切换，不是 OD 模拟单总线。
2. **ADC1 / USART1 / DMA1 不要在 CubeMX 里勾**。勾了会在 `MX_ADC1_Init()` 里再配一遍，和 `bsp_adc.c` 的 `HAL_ADC_MspInit()` 重复配置，还容易在 CubeMX 重生成时被改掉。S6 的串口同理。

本阶段 CubeMX **没有新增配置**，直接沿用 S3 的 `.ioc`（FSMC + TIM1 时基 + EXTI 优先级 6）重新 GENERATE CODE 即可。

---

## S4.3 你要亲手敲的代码（完整）

在 `Source_Study/Core/BSP/` 下新建四个文件，照下面代码块整份敲。

### 文件 1：`Core/BSP/dht11.h`（整份敲）

```c
 #ifndef __DHT11_H
#define __DHT11_H

#include "main.h"

/* ==========================================================================
 * DHT11 单总线温湿度传感器驱动
 *
 * 接线(精英版 V2 的 J2 排针 / 或直接用杜邦线):
 *   DHT11  VCC  -> 3.3V  (模块自带 LDO 的也可接 5V, 裸传感器必须 3.3V)
 *   DHT11  DATA -> PG9   (必须接 4.7K 上拉电阻到 3.3V!)
 *   DHT11  GND  -> GND
 *
 * 注意: PG9 在精英板 V2 上没有复用为 FSMC 或其他外设, 可放心当普通 IO 用。
 * ==========================================================================
 */

/* --- 数据脚定义: 改这里就能换引脚 --- */
#define DHT11_GPIO_Port     GPIOG
#define DHT11_Pin           GPIO_PIN_9

/* --- 时序阈值(单位 us), 来自 DHT11 datasheet --- */
#define DHT11_START_LOW_US  18000U   /* 主机拉低起始信号, >= 18ms */
#define DHT11_START_HIGH_US 30U      /* 主机释放总线后等待 20~40us */
#define DHT11_BIT_1_MIN_US  40U      /* 高电平 > 40us 判为 '1', 否则为 '0'
                                      * (0 -> 26~28us;  1 -> 70us) */

/* 一次采集结果 */
typedef struct
{
    uint8_t humi_int;       /* 湿度整数部分 (%)  */
    uint8_t humi_dec;       /* 湿度小数部分, DHT11 恒为 0 */
    uint8_t temp_int;       /* 温度整数部分 (C)  */
    uint8_t temp_dec;       /* 温度小数部分, DHT11 恒为 0 */
    uint8_t valid;          /* 1 = 校验通过, 数据有效; 0 = 无效(保持旧值) */
} DHT11_Data_t;

/**
 * @brief  初始化 DHT11(开 GPIOG 时钟 + 开 DWT 微秒计数器 + 拉高总线)
 * @note   1) 必须在 SystemClock_Config() 之后调用, 否则 SystemCoreClock 不对,
 *            DWT 延时会算错;
 *         2) 内部用了 vTaskDelay(), 所以只能在任务体里调用, 不能放在 main()
 *            的调度器启动之前。
 */
void DHT11_Init( void );

/**
 * @brief  读取一次温湿度
 * @param  pData : 结果存放处
 * @retval 1 = 读成功且校验通过; 0 = 失败(超时或校验错), 此时 pData 不修改
 * @note   两次调用之间建议间隔 >= 1s, 本工程用 2s。
 *         读取过程约 5ms 处于临界区(关调度), 调用者无需额外保护。
 */
uint8_t DHT11_Read( DHT11_Data_t *pData );

#endif /* __DHT11_H */
```

### 文件 2：`Core/BSP/dht11.c`（整份敲）

```c
#include "dht11.h"

#include "FreeRTOS.h"
#include "task.h"

/* ==========================================================================
 * Why use DWT for microsecond delays?
 * --------------------------------------------------------------------------
 * HAL_Delay() has a 1 ms granularity, but the DHT11 timing is microsecond
 * level: a '0' bit is a 26 us high pulse, a '1' bit is 70 us. Every Cortex-M3
 * carries a 24-bit cycle counter, DWT->CYCCNT, which increments once per CPU
 * cycle. At 72 MHz 1 us = 72 counts, which is plenty of resolution. It is not
 * affected by interrupts or by RTOS scheduling, which makes it the most
 * reliable bare-metal microsecond time source available here.
 * ==========================================================================
 */

static uint32_t usTicks = 72U;      /* CPU cycles per microsecond, recomputed
                                     * in DHT11_Init() from SystemCoreClock */

/* ------------------------------------------------------------------ */
/*                        Low level helpers                           */
/* ------------------------------------------------------------------ */

/**
 * @brief  Enable the DWT cycle counter (it is off by default on Cortex-M3).
 */
static void DWT_Init( void )
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;  /* grant access to DWT   */
    DWT->CYCCNT       = 0UL;                         /* reset the counter     */
    DWT->CTRL        |= DWT_CTRL_CYCCNTENA_Msk;      /* start counting        */
}

/**
 * @brief  Blocking microsecond delay.
 * @param  us : microseconds to wait
 * @note   Relies on unsigned 32-bit wrap-around for the subtraction, which is
 *         well defined, so a counter roll-over in the middle is harmless.
 */
static void DelayUs( uint32_t us )
{
    uint32_t start = DWT->CYCCNT;
    uint32_t wait  = us * usTicks;

    while( ( DWT->CYCCNT - start ) < wait )
    {
        /* spin */
    }
}

/**
 * @brief  Configure PG9 as push-pull output (host pulls the bus low).
 */
static void PinMode_Output( void )
{
    GPIO_InitTypeDef gpio = { 0 };

    gpio.Pin   = DHT11_Pin;
    gpio.Mode  = GPIO_MODE_OUTPUT_PP;
    gpio.Pull  = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init( DHT11_GPIO_Port, &gpio );
}

/**
 * @brief  Configure PG9 as input with pull-up (release the bus; the external
 *         4.7K resistor holds it high).
 */
static void PinMode_Input( void )
{
    GPIO_InitTypeDef gpio = { 0 };

    gpio.Pin   = DHT11_Pin;
    gpio.Mode  = GPIO_MODE_INPUT;
    gpio.Pull  = GPIO_PULLUP;       /* internal pull-up is ~40K: a fallback
                                     * only, an external 4.7K is still advised */
    HAL_GPIO_Init( DHT11_GPIO_Port, &gpio );
}

/**
 * @brief  Wait until the bus reaches the given level, with a timeout.
 * @param  level     : level to wait for (GPIO_PIN_RESET / GPIO_PIN_SET)
 * @param  timeoutUs : how long to wait before giving up
 * @retval 0 = level reached; 1 = timed out (sensor silent or disconnected)
 */
static uint8_t WaitForLevel( GPIO_PinState level, uint32_t timeoutUs )
{
    uint32_t start = DWT->CYCCNT;
    uint32_t wait  = timeoutUs * usTicks;

    while( HAL_GPIO_ReadPin( DHT11_GPIO_Port, DHT11_Pin ) != level )
    {
        if( ( DWT->CYCCNT - start ) > wait )
        {
            return 1U;      /* timeout */
        }
    }
    return 0U;
}

/**
 * @brief  Read one byte (8 bits) from the bus.
 * @retval the byte; 0 if a timeout happened mid-byte. The caller then discards
 *         the whole frame because the checksum will not match.
 */
static uint8_t ReadByte( void )
{
    uint8_t i;
    uint8_t data = 0U;

    for( i = 0U; i < 8U; i++ )
    {
        uint32_t t0;
        uint32_t highUs;

        data <<= 1;

        /* Every bit starts with a 50 us low pulse */
        if( WaitForLevel( GPIO_PIN_RESET, 100U ) != 0U )
        {
            return 0U;
        }

        /* Low ends -> high begins; start measuring here */
        if( WaitForLevel( GPIO_PIN_SET, 100U ) != 0U )
        {
            return 0U;
        }
        t0 = DWT->CYCCNT;

        /* Wait for that high pulse to end: that gives us its width */
        WaitForLevel( GPIO_PIN_RESET, 100U );

        highUs = ( DWT->CYCCNT - t0 ) / usTicks;

        if( highUs > DHT11_BIT_1_MIN_US )
        {
            data |= 0x01U;      /* 70 us -> '1' */
        }
        /* 26..28 us -> '0', nothing to do */
    }

    return data;
}

/* ------------------------------------------------------------------ */
/*                            Public API                              */
/* ------------------------------------------------------------------ */

void DHT11_Init( void )
{
    __HAL_RCC_GPIOG_CLK_ENABLE();   /* harmless even if CubeMX already did it */

    usTicks = SystemCoreClock / 1000000UL;   /* 72 MHz -> 72 */

    DWT_Init();

    PinMode_Output();
    HAL_GPIO_WritePin( DHT11_GPIO_Port, DHT11_Pin, GPIO_PIN_SET );  /* idle = high */

    vTaskDelay( pdMS_TO_TICKS( 1000 ) );     /* 1 s to pass the power-on
                                              * unstable period */
}

uint8_t DHT11_Read( DHT11_Data_t *pData )
{
    uint8_t buf[ 5 ];
    uint8_t i;
    uint8_t sum;

    if( pData == NULL )
    {
        return 0U;
    }

    /* ------- 1. Host sends the start signal -----------------------------
     * Pull low for >= 18 ms. We use vTaskDelay for these 20 ms so the
     * scheduler can run other tasks instead of burning CPU. This part is not
     * timing critical, so a slightly longer low pulse does no harm.        */
    PinMode_Output();
    HAL_GPIO_WritePin( DHT11_GPIO_Port, DHT11_Pin, GPIO_PIN_RESET );
    vTaskDelay( pdMS_TO_TICKS( 20 ) );

    HAL_GPIO_WritePin( DHT11_GPIO_Port, DHT11_Pin, GPIO_PIN_SET );
    DelayUs( DHT11_START_HIGH_US );          /* release the bus for 20..40 us */

    PinMode_Input();                         /* switch to input, hand the bus
                                              * over to the sensor */

    /* ------- 2. From here on timing is strict: lock the scheduler -------
     * taskENTER_CRITICAL() writes BASEPRI = 5, masking every interrupt with
     * a priority number >= 5 and stopping task switches. A single interrupt
     * stealing a few hundred microseconds here would smear all 40 bit widths
     * and the result would be garbage.                                     */
    taskENTER_CRITICAL();

    /* DHT11 response: 80 us low, then 80 us high */
    if( WaitForLevel( GPIO_PIN_RESET, 100U ) != 0U )    /* wait for low */
    {
        taskEXIT_CRITICAL();
        PinMode_Output();
        HAL_GPIO_WritePin( DHT11_GPIO_Port, DHT11_Pin, GPIO_PIN_SET );
        return 0U;
    }

    if( WaitForLevel( GPIO_PIN_SET, 100U ) != 0U )      /* wait for high */
    {
        taskEXIT_CRITICAL();
        PinMode_Output();
        HAL_GPIO_WritePin( DHT11_GPIO_Port, DHT11_Pin, GPIO_PIN_SET );
        return 0U;
    }

    /* ------- 3. Receive 40 bits = 5 bytes -------------------------------
     * Order: humidity int / humidity dec / temperature int / temp dec /
     * checksum                                                            */
    for( i = 0U; i < 5U; i++ )
    {
        buf[ i ] = ReadByte();
    }

    taskEXIT_CRITICAL();

    /* Release the bus back to the idle state */
    PinMode_Output();
    HAL_GPIO_WritePin( DHT11_GPIO_Port, DHT11_Pin, GPIO_PIN_SET );

    /* ------- 4. Verify -------------------------------------------------
     * Checksum = low 8 bits of the sum of the first 4 bytes                */
    sum = ( uint8_t )( buf[ 0 ] + buf[ 1 ] + buf[ 2 ] + buf[ 3 ] );

    if( sum != buf[ 4 ] )
    {
        return 0U;      /* corrupt frame, throw it away */
    }

    pData->humi_int = buf[ 0 ];
    pData->humi_dec = buf[ 1 ];
    pData->temp_int = buf[ 2 ];
    pData->temp_dec = buf[ 3 ];
    pData->valid    = 1U;

    return 1U;
}
```

### 文件 3：`Core/BSP/bsp_adc.h`（整份敲）

```c
#ifndef __BSP_ADC_H
#define __BSP_ADC_H

#include "main.h"

/* 板载电位器 -> ADC1_IN1(PA1), 12 位, 参考 3.3V。
 * 单次软件触发, 采集任务里轮询读, 不用 DMA。 */

void     BSP_ADC_Init( void );
uint16_t BSP_ADC_ReadRaw( void );                    /* 0~4095, 超时失败返回上次值 */
uint16_t BSP_ADC_ToMillivolt( uint16_t raw );        /* raw -> mV */

#endif /* __BSP_ADC_H */
```

### 文件 4：`Core/BSP/bsp_adc.c`（整份敲）

```c
#include "bsp_adc.h"

static ADC_HandleTypeDef hadc1;
static uint16_t          last_raw = 0U;

/* CubeMX 没配 ADC, 这里直接覆盖 HAL 的弱函数, 做时钟 + PA1 模拟输入。 */
void HAL_ADC_MspInit( ADC_HandleTypeDef *hadc )
{
    GPIO_InitTypeDef        gpio = { 0 };
    RCC_PeriphCLKInitTypeDef clk = { 0 };

    if( hadc->Instance != ADC1 )
    {
        return;
    }

    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_ADC1_CLK_ENABLE();

    /* ADC 时钟 72MHz / 6 = 12MHz (< 14MHz 上限) */
    clk.PeriphClockSelection = RCC_PERIPHCLK_ADC;
    clk.AdcClockSelection    = RCC_ADCPCLK2_DIV6;
    HAL_RCCEx_PeriphCLKConfig( &clk );

    gpio.Pin  = GPIO_PIN_1;
    gpio.Mode = GPIO_MODE_ANALOG;
    HAL_GPIO_Init( GPIOA, &gpio );
}

void BSP_ADC_Init( void )
{
    ADC_ChannelConfTypeDef ch = { 0 };

    hadc1.Instance                   = ADC1;
    hadc1.Init.ScanConvMode          = ADC_SCAN_DISABLE;
    hadc1.Init.ContinuousConvMode    = DISABLE;
    hadc1.Init.DiscontinuousConvMode = DISABLE;
    hadc1.Init.ExternalTrigConv      = ADC_SOFTWARE_START;
    hadc1.Init.DataAlign             = ADC_DATAALIGN_RIGHT;
    hadc1.Init.NbrOfConversion       = 1U;
    HAL_ADC_Init( &hadc1 );

    ch.Channel      = ADC_CHANNEL_1;
    ch.Rank         = ADC_REGULAR_RANK_1;
    ch.SamplingTime = ADC_SAMPLETIME_55CYCLES_5;
    HAL_ADC_ConfigChannel( &hadc1, &ch );

    HAL_ADCEx_Calibration_Start( &hadc1 );   /* 上电校准一次即可 */
}

uint16_t BSP_ADC_ReadRaw( void )
{
    HAL_ADC_Start( &hadc1 );

    if( HAL_ADC_PollForConversion( &hadc1, 10U ) == HAL_OK )
    {
        last_raw = ( uint16_t ) HAL_ADC_GetValue( &hadc1 );
    }

    HAL_ADC_Stop( &hadc1 );
    return last_raw;
}

uint16_t BSP_ADC_ToMillivolt( uint16_t raw )
{
    /* 12 位满量程 4095 对应 3300mV, 32 位中间值不会溢出 */
    return ( uint16_t )( ( ( uint32_t ) raw * 3300U ) / 4095U );
}
```

---

## S4.4 四个必须理解的机制

### 1）DWT 微秒延时为什么可靠

Cortex-M3 内部有个 24 位周期计数器 `DWT->CYCCNT`，**每个 CPU 周期加 1**。72MHz 时 1µs = 72 个计数，分辨率绰绰有余，而且**不受中断和任务切换影响**（它是硬件计数器，不是软件节拍）。

- `DWT_Init()`：置 `DEMCR.TRCENA` 打开调试模块访问权，清零 `CYCCNT`，置 `CTRL.CYCCNTENA` 开始计数。
- `usTicks = SystemCoreClock / 1000000UL` → 72；`DelayUs(us)` 就是自旋等 `CYCCNT - start >= us * usTicks`。
- 32 位无符号减法天然处理计数器溢出回绕，不需要特殊判断。

### 2）≥1s 采样间隔与临界区

DHT11  datasheet 要求两次读取间隔 **≥1s**，本工程用 **2s**（S5 的 `2000ms`）。`DHT11_Init()` 里先 `vTaskDelay(1000)` 躲开上电不稳定期。

发完起始信号后，从等待响应到收完 40 位，代码调用 `taskENTER_CRITICAL()` / `taskEXIT_CRITICAL()`，约 5ms 内关调度、屏蔽优先级 ≥5 的中断，避免被打断后把位宽测歪。调用者不需要额外保护。

### 3）校验失败怎么处理

5 字节帧 = 湿度整数 + 湿度小数 + 温度整数 + 温度小数 + 校验和；校验和 = 前 4 字节之和的低 8 位。

- `sum != buf[4]` → **直接 `return 0`，`pData` 一个字节都不改**（保留调用者手里的旧值）。
- 超时同样返回 0，并把总线恢复成输出高。
- S5 的 `Dht11Task` 收到 0 后会把 `valid=0` 打进数据包，LCD 显示红色 `--.- C` / `Status: ERR `，并且 OK/E 计数里的 E 加 1。**不要读到失败就死循环重试**，那会破坏 ≥1s 间隔。

### 4）raw → mV 换算

12 位 ADC：0~4095 对应 0~3300mV（参考电压 3.3V）：

```c
mV = raw * 3300 / 4095
```

中间用 `uint32_t` 防溢出（raw=4095 时乘积约 13.5M）。若你的板子 3.3V 实测不是精确 3.3V，误差会直接体现出来；要精确就先量 VDDA 再改这个常数。

---

## S4.5 往根 `CMakeLists.txt` 追加

在 S3 的 `target_sources(...)` 里继续加两行（`Core/BSP` include 路径已经有了，不用重复加）：

```cmake
# 在 target_sources(${CMAKE_PROJECT_NAME} PRIVATE ...) 里追加：
    Core/BSP/dht11.c
    Core/BSP/bsp_adc.c
```

如果 S3 用的是独立 block 写法，就扩展成：

```cmake
# S3 + S4: 板级驱动
target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    Core/BSP/lcd.c
    Core/BSP/dht11.c
    Core/BSP/bsp_adc.c
)
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
    Core/BSP
)
```

> `bsp_adc.c` 里的 `HAL_ADC_MspInit()` 覆盖 HAL 的 `__weak` 版本，不需要在 `.ioc` 里开 ADC；同理 S6 的串口也不要现在加。

---

## S4.6 临时测试代码（放进 S2 的某个任务体）

在 `main.c` include 区加：

```c
#include "dht11.h"
#include "bsp_adc.h"
```

在某个任务（推荐给 DHT11 用的那个任务）里加一次初始化 + 循环读取：

```c
    DHT11_Data_t dht;
    uint16_t     raw, mv;

    DHT11_Init();                  /* 必须在任务里调：内部有 vTaskDelay(1000) */

    for( ;; )
    {
        if( DHT11_Read( &dht ) != 0U )
        {
            /* 调试器在这里看 dht.temp_int / dht.humi_int / dht.valid */
        }
        raw = BSP_ADC_ReadRaw();
        mv  = BSP_ADC_ToMillivolt( raw );   /* 调试器看 mv */

        vTaskDelay( pdMS_TO_TICKS( 2000 ) );  /* >= 1s */
    }
```

> `BSP_ADC_Init()` **没有 RTOS 调用**，可以在 `main()` 里 `MX_FSMC_Init()` 之后、`vTaskStartScheduler()` 之前调一次（S5 的 main.c 就是这么做的）。别在每个任务里反复初始化 ADC。

---

## S4.7 编译、烧录、调试验证

```powershell
cd D:\STM32CubeMX-6.11.1-Win\project\Source_Study
cmake --preset Debug
cmake --build --preset Debug
arm-none-eabi-size build\Debug\Source_Study.elf
```

烧录同 S3。验证主要靠调试器（VS Code Cortex-Debug，F5 下载后**再按一次 F5** 继续运行）：

- 在 `DHT11_Read()` 成功分支打断点，展开局部变量 `dht`：
  - `humi_int` 约 40~60，`temp_int` 约 20~30，`valid == 1`；
- 在 `BSP_ADC_ToMillivolt()` 后打断点看 `mv`（0~3300）。
- 函数调用栈里确认 `usTicks == 72`（SystemCoreClock=72MHz）。

---

## S4.8 验证清单（全部打勾才进 S5）

- [ ] 调试器里 `dht.valid == 1`，并且 `temp_int` / `humi_int` 是合理数值（不是 0 或 255）。
- [ ] **用手捂住 DHT11（别碰引脚）十几秒**，温度整数缓慢上升；松开后缓慢回落。
- [ ] 转动板载电位器，`BSP_ADC_ReadRaw()` 在 0~4095 间变化，`mv` 在 0~3300 间平滑变化。
- [ ] 拔掉 DHT11 或把 DATA 断开，`DHT11_Read()` 返回 0，`dht` 保持旧值不被改写。
- [ ] `usTicks == 72`，`DWT->CTRL` 的 `CYCCNTENA` 位为 1。
- [ ] 两次读取间隔 ≥1s（实测 2s），没有疯狂重试。
- [ ] `cmake --build --preset Debug` 零错误。

---

## S4.9 常见坑

| 现象 | 原因 / 处理 |
|---|---|
| `DHT11_Read()` 永远返回 0 | 没接 4.7K 上拉（模块的已焊，裸传感器要自己焊）；供电不是 3.3V；PG9 接线错；间隔 <1s |
| 数据乱跳、校验总失败 | 临界区被破坏（中断优先级配错）；`DWT` 没使能导致 `DelayUs` 不工作；`SystemCoreClock` 不对导致 `usTicks` 算错 |
| 卡在 `DHT11_Read()` 里出不来 | `WaitForLevel` 超时路径漏写 `taskEXIT_CRITICAL()`；检查原工程的两个失败分支都先退临界区再恢复总线 |
| 在 `main()` 里调 `DHT11_Init()` 后死机 | 它内部有 `vTaskDelay()`，**必须在调度器启动后的任务体里调用** |
| ADC 读数恒定 0 或 4095 | PA1 没配成模拟输入；ADC 时钟超 14MHz（要 72/6=12MHz）；电位器两端没接 3.3V/GND |
| ADC 毫伏值偏差大 | 参考电压不是精确 3.3V；`raw * 3300 / 4095` 的常数按实测 VDDA 调整 |
| 编译报 `HAL_ADC_MspInit` 重复定义 | CubeMX 里又开了 ADC1；关掉 `.ioc` 里的 ADC，只保留 BSP 手写版本（S6 串口同理） |
| `CoreDebug` / `DWT` 未定义头文件 | `stm32f1xx_hal.h` 已包含 CMSIS core 头；确认用的不是裁剪掉的裸 include |
| 手捂传感器温度没变化 | DHT11 响应慢，捂 10~30s；别捂引脚/焊盘，避免短路；湿度只有整数本就不敏感 |

---

## S4.10 这一关你真正学到的东西

1. **µs 级时序靠硬件计数器**：DWT 的 `CYCCNT` 是 Cortex-M3 自带的最可靠时间源，不依赖 SysTick/TIM。
2. **单总线要动态切 IO 模式**：推挽输出拉低发命令 → 输入上拉放手读数据 → 再拉高回空闲；CubeMX 配成哪种都会被 BSP 覆盖。
3. **失败要"丢弃 + 上报无效"，不是死等重试**：校验失败不修改 `pData`，由上层显示 ERR 并计数。
4. **CubeMX 与手写的边界**：ADC1/USART1/DMA 故意不放 `.ioc`，BSP 里覆盖 `HAL_ADC_MspInit()`，重生成也不会丢。

**完成判定**：S4.8 全部打勾 → 回复"下一步"，我展开 **S5：三任务数据管道与 UI（`SensorData_t`、两条队列、定长字符串刷新）**。
