# S10　低功耗：采样间隔进 Stop + RTC 闹钟唤醒

> **依赖阶段**：必须先完成 **S0~S9**（时钟/GPIO/FreeRTOS/LCD/DHT11/ADC/三任务/串口 DMA/自定义协议/Modbus/Flash 参数）。
> 本阶段直接改你在 `D:\STM32CubeMX-6.11.1-Win\project\Source_Study\` 里的工程；
> `Source\` 原工程**只读对照**，不要改它。
> 本阶段只做一件事：把 S5 里"任务空等"的那段 `vTaskDelay( period )` 换成"**芯片真的睡着**"，然后自己拿表测电流。

---

## S10.0 这一关的目标

跑通以后你要能说清三件事：

1. `vTaskDelay()` 只是让**任务**不运行，芯片还在 72MHz 全速耗电；`Stop` 是让**芯片**停下来。
2. F103 的 RTC 闹钟是"**绝对时刻**"（几点几分几秒响），没有"再过 N 毫秒响"，所以闹钟精度是**秒级**，零头用 `vTaskDelay` 补。
3. Stop 停掉了 HSE/PLL，唤醒后第一件事必须是 `SystemClock_Config()` 重建 72MHz，再恢复外设时钟。

目标现象：**采样周期仍是 2 秒，LCD 照常刷新，串口照常每周期上报 18 字节，但采样间隔里芯片在 Stop**；电流从 mA 级掉到你实测的 μA 级（数字自己测，别抄）。

---

## S10.1 硬件怎么接 / 怎么测

| 对象 | 接法 | 本阶段是否要动 |
|---|---|---|
| ST-Link | SWDIO / SWCK / GND / 3.3V → 板载调试排针 | 已接好，不动 |
| 板载 USB | 接 PC（供电 + CH340） | 已接好，不动；与 ST-Link 供电**二选一** |
| LCD 模块 | 带排线，插板载 FSMC 座 | **已接好，不用动** |
| DHT11 模块 | 带排线，DATA→PG9，已焊上拉 | **已接好，不用动** |
| 万用表 | **串联**进 3.3V 供电回路（断开原来的一根 3.3V 线，表笔接断开的两端） | 本阶段新增，测运行/Stop 电流 |
| 示波器 + 采样电阻 | 在 3.3V 回路**串一只小电阻**（如 10Ω），探头测电阻两端压降 | 本阶段新增，测唤醒瞬间峰值 |

测电流的三档：

- **运行态**：取消本阶段的 Stop（临时把 `BSP_LP_EnterStopSec()` 那行注释掉），万用表串 3.3V，读一个稳定值。
- **Stop 态**：恢复代码，正常 2 秒周期采样，在采样间隙读万用表（平均电流）。
- **唤醒峰值**：示波器看采样电阻上的压降波形，最大值 ÷ 电阻值 = 峰值电流。

> 注意：ST-Link 连着调试时，内核频繁 `WFI` 可能让调试器偶尔断连；测功耗建议烧完程序**拔掉 ST-Link**，只用 USB 供电。
> 另外 Stop 期间 LCD 的 FSMC 时钟也被关掉，LCD 画面会"冻住"；醒来恢复时钟并收到新数据后继续刷新，中间那一下停顿是正常的。

### 为什么 Stop 期间要把空闲 GPIO 设成模拟输入

数字输入脚内部有施密特触发器，悬空时电平会随机翻转，翻转就要耗电。本板 **GPIOC / GPIOF 完全没用**，把它们全部设成 `GPIO_MODE_ANALOG` + `GPIO_NOPULL`，相当于断开这个翻转电路，断掉漏电流。

⚠️ 只动 C、F 两组。A/B/D/E/G 上有 LED、按键、LCD、DHT11、串口，乱设成模拟输入板子就废了。

Stop 期间还会关掉 `ADC1 / USART1 / DMA1 / FSMC` 的时钟（寄存器内容**不丢**，醒来电水务必打开就行）。RTC 跑在 LSE/LSI 上，与主时钟无关，所以它能叫醒芯片。

---

## S10.2 CubeMX 怎么配

1. **RCC → Low Speed Clock (LSE)**：选 **Crystal/Ceramic Resonator**（精英板板载 32.768kHz 晶振）。
   - 如果你的板子**没焊这颗晶振**，选 **Disable**；代码里 `HAL_RCC_OscConfig()` 会失败并**自动回退 LSI**。
   - LSI 是内部约 40kHz 振荡器，精度差（温漂大），2 秒闹钟可能偏到 2.1 秒甚至更多；功能完整但不是精准时钟。
2. **SYS → Timebase Source** 仍然是 **TIM1**（S1 定的），SysTick 留给 FreeRTOS。
   - Stop 期间内核时钟停，**SysTick 和 TIM1 时基都会停**，醒来后不会自动补上睡眠时间。
3. **RTC 外设**：**不要在 CubeMX 里勾 Activate**。本工程的 RTC 初始化全部手写在 `bsp_lowpower.c` 里（放 BSP 是为了 CubeMX 重生成冲不掉）；勾了 Activate 会生成 `MX_RTC_Init()`，跟手写初始化重复。
   - 但要确认 `Core/Inc/stm32f1xx_hal_conf.h` 里有这一行（CubeMX 重生成后要复查）：
     `#define HAL_RTC_MODULE_ENABLED   /* 低功耗: RTC 闹钟唤醒 Stop 模式 */`
    没有它，HAL 的 RTC 代码根本不参与编译。
4. **RTC 闹钟 + EXTI17**：`HAL_RTC_SetAlarm_IT()` 内部已经打开 EXTI 线 17，**CubeMX 里没有独立的 EXTI17 引脚可点**，不用配 GPIO。你只需要在 `stm32f1xx_it.c` 里提供 `RTC_Alarm_IRQHandler()`（下面给代码）。
5. **NVIC**：RTC 闹钟中断优先级数值必须 **≥5**（FreeRTOS 规矩），代码里用 `HAL_NVIC_SetPriority( RTC_Alarm_IRQn, 5U, 0U )` 设置，CubeMX 里不用动。
6. **GENERATE CODE** 后，把下面几个手写文件加进工程即可。

---

## S10.3 你要亲手敲的代码（完整）

> 敲法：下面每个文件都是**整份可敲**的，照着一个字一个字敲，注释也敲。
> 不要从 `Source\` 复制粘贴——那是答案，你敲完再对照。

### 文件 1：`Core/BSP/bsp_lowpower.h`（整份敲）

```c
#ifndef __BSP_LOWPOWER_H
#define __BSP_LOWPOWER_H

#include "main.h"

/* Stop 模式 + RTC 闹钟唤醒（STM32F103 只有日历闹钟，无 WakeUpTimer）。
 *
 * 注意：
 * 1. 闹钟精度 = 秒级（F1 的 RTC 闹钟寄存器只有时/分/秒）。采样周期不是
 *    整秒时，剩余毫秒用 vTaskDelay 补。
 * 2. LSE(32.768kHz) 优先，板上没有晶振则回退 LSI(~40kHz)，后者误差较大。
 * 3. Stop 期间内核时钟停，FreeRTOS 的 SysTick / HAL 的 TIM1 时基都会停，
 *    唤醒后系统时钟由 SystemClock_Config() 重建；tick 不计入睡眠时间，
 *    所以 xTaskGetTickCount() 作为时间戳会有累计偏差（本项目只用于显示）。
 */

extern RTC_HandleTypeDef hrtc;

void     BSP_LP_Init( void );
uint32_t BSP_LP_EnterStopSec( uint32_t sec );   /* 返回实际睡眠秒数，0=失败 */

#endif /* __BSP_LOWPOWER_H */
```

### 文件 2：`Core/BSP/bsp_lowpower.c`（整份敲）

```c
/* ============================================================================
 * bsp_lowpower.c - Stop 模式 + RTC 闹钟唤醒
 *
 * 进入 Stop 前：设 RTC 闹钟 -> 关 ADC/USART1/DMA1/FSMC 时钟 -> 空闲 GPIO 设模拟输入
 * 唤醒后：SystemClock_Config() 重建 72MHz -> 恢复外设时钟 -> 清闹钟标志
 *
 * RTC 闹钟由 HAL_RTC_SetAlarm_IT() 配置，它内部已经打开 EXTI 线 17；
 * 我们只需要在 stm32f1xx_it.c 里提供 RTC_Alarm_IRQHandler。
 * ========================================================================== */
#include "bsp_lowpower.h"
#include <string.h>

RTC_HandleTypeDef hrtc;

/* main.c 的 SystemClock_Config() 是非 static 的，这里直接复用 */
extern void SystemClock_Config( void );

/* -------------------- 空闲口设模拟输入：断掉输入施密特触发的翻转电流 -------------------- */
static void BSP_LP_IdleGpioAnalog( void )
{
    GPIO_InitTypeDef g;

    /* GPIOC / GPIOF 在本板上完全没用，睡眠和运行时都保持模拟输入 */
    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_GPIOF_CLK_ENABLE();

    memset( &g, 0, sizeof( g ) );
    g.Pin  = GPIO_PIN_All;
    g.Mode = GPIO_MODE_ANALOG;
    g.Pull = GPIO_NOPULL;

    HAL_GPIO_Init( GPIOC, &g );
    HAL_GPIO_Init( GPIOF, &g );

    __HAL_RCC_GPIOC_CLK_DISABLE();
    __HAL_RCC_GPIOF_CLK_DISABLE();
}

/* -------------------- RTC 初始化：LSE 优先，失败回退 LSI -------------------- */
void BSP_LP_Init( void )
{
    RCC_OscInitTypeDef       osc;
    RCC_PeriphCLKInitTypeDef pclk;
    RTC_TimeTypeDef          t;
    RTC_DateTypeDef          d;
    uint32_t                 src;

    /* 备份域写保护：要改 RTC 时钟源必须先开 PWR/BKP 时钟并使能访问 */
    __HAL_RCC_PWR_CLK_ENABLE();
    __HAL_RCC_BKP_CLK_ENABLE();
    HAL_PWR_EnableBkUpAccess();

    memset( &osc, 0, sizeof( osc ) );
    osc.OscillatorType = RCC_OSCILLATORTYPE_LSE;
    osc.LSEState       = RCC_LSE_ON;

    if( HAL_RCC_OscConfig( &osc ) == HAL_OK )
    {
        src = RCC_RTCCLKSOURCE_LSE;
    }
    else
    {
        /* 没有 32.768kHz 晶振时用内部 LSI；精度差但功能完整 */
        memset( &osc, 0, sizeof( osc ) );
        osc.OscillatorType = RCC_OSCILLATORTYPE_LSI;
        osc.LSIState       = RCC_LSI_ON;
        ( void ) HAL_RCC_OscConfig( &osc );
        src = RCC_RTCCLKSOURCE_LSI;
    }

    memset( &pclk, 0, sizeof( pclk ) );
    pclk.PeriphClockSelection = RCC_PERIPHCLK_RTC;
    pclk.RTCClockSelection    = src;
    ( void ) HAL_RCCEx_PeriphCLKConfig( &pclk );
    __HAL_RCC_RTC_ENABLE();

    hrtc.Instance        = RTC;
    hrtc.Init.AsynchPrediv = RTC_AUTO_1_SECOND;   /* 自动算成 1Hz 时基 */
    hrtc.Init.OutPut       = RTC_OUTPUTSOURCE_NONE;

    if( HAL_RTC_Init( &hrtc ) != HAL_OK )
    {
        return;
    }

    /* 每次上电重置为 00:00:00。闹钟是"绝对时刻"，所以必须先有时钟基准。
     * 若需要跨复位保持时间，可改用 BKP 寄存器存上次时间。 */
    memset( &t, 0, sizeof( t ) );
    memset( &d, 0, sizeof( d ) );
    t.Hours = 0U; t.Minutes = 0U; t.Seconds = 0U;
    d.WeekDay       = RTC_WEEKDAY_MONDAY;
    d.Month         = RTC_MONTH_JANUARY;
    d.Date          = 1U;
    d.Year          = 26U;
    ( void ) HAL_RTC_SetTime( &hrtc, &t, RTC_FORMAT_BIN );
    ( void ) HAL_RTC_SetDate( &hrtc, &d, RTC_FORMAT_BIN );

    /* FreeRTOS 要求：调用 HAL/FreeRTOS API 的中断优先级数值 >= 5 */
    HAL_NVIC_SetPriority( RTC_Alarm_IRQn, 5U, 0U );
    HAL_NVIC_EnableIRQ( RTC_Alarm_IRQn );

    BSP_LP_IdleGpioAnalog();
}

/* -------------------- 进 Stop，被 RTC 闹钟唤醒后返回 -------------------- */
uint32_t BSP_LP_EnterStopSec( uint32_t sec )
{
    RTC_TimeTypeDef  now;
    RTC_DateTypeDef  date;
    RTC_AlarmTypeDef alarm;
    uint32_t         absSec;

    if( ( sec == 0U ) || ( sec > 3600U ) )
    {
        return 0U;
    }

    /* 1) 算闹钟的绝对时刻。必须连 GetDate 一起调用，否则影子寄存器不解锁。 */
    memset( &now,  0, sizeof( now ) );
    memset( &date, 0, sizeof( date ) );
    ( void ) HAL_RTC_GetTime( &hrtc, &now,  RTC_FORMAT_BIN );
    ( void ) HAL_RTC_GetDate( &hrtc, &date, RTC_FORMAT_BIN );

    absSec = ( uint32_t ) now.Hours * 3600U +
             ( uint32_t ) now.Minutes * 60U +
             ( uint32_t ) now.Seconds + sec;

    memset( &alarm, 0, sizeof( alarm ) );
    alarm.Alarm             = RTC_ALARM_A;
    alarm.AlarmTime.Hours   = ( uint8_t ) ( ( absSec / 3600U ) % 24U );
    alarm.AlarmTime.Minutes = ( uint8_t ) ( ( absSec / 60U ) % 60U );
    alarm.AlarmTime.Seconds = ( uint8_t ) ( absSec % 60U );

    if( HAL_RTC_SetAlarm_IT( &hrtc, &alarm, RTC_FORMAT_BIN ) != HAL_OK )
    {
        return 0U;
    }

    /* 2) 关掉用不到的外设时钟。寄存器内容不丢，Stop 退出后原样恢复。 */
    __HAL_RCC_ADC1_CLK_DISABLE();
    __HAL_RCC_USART1_CLK_DISABLE();
    __HAL_RCC_DMA1_CLK_DISABLE();
    __HAL_RCC_FSMC_CLK_DISABLE();

    /* 3) 清唤醒标志，执行 WFI（SLEEPDEEP=1 -> Stop 模式） */
    __HAL_PWR_CLEAR_FLAG( PWR_FLAG_WU );
    HAL_PWR_EnterSTOPMode( PWR_LOWPOWERREGULATOR_ON, PWR_STOPENTRY_WFI );

    /* 4) 醒来第一件事：重建系统时钟。Stop 会停掉 HSE/PLL，硬件不会自动恢复。
     *    SystemClock_Config() 内部重新开 HSE、锁 PLL、设 FLASH_LATENCY。 */
    SystemClock_Config();

    __HAL_RCC_ADC1_CLK_ENABLE();
    __HAL_RCC_DMA1_CLK_ENABLE();
    __HAL_RCC_USART1_CLK_ENABLE();
    __HAL_RCC_FSMC_CLK_ENABLE();

    /* 5) 关闹钟中断并清标志，避免立即再次唤醒 */
    __HAL_RTC_ALARM_DISABLE_IT( &hrtc, RTC_IT_ALRA );
    __HAL_RTC_ALARM_CLEAR_FLAG( &hrtc, RTC_FLAG_ALRAF );
    __HAL_RTC_ALARM_EXTI_CLEAR_FLAG();

    return sec;
}
```

### 文件 3：`Core/Src/stm32f1xx_it.c`（在 `/* USER CODE BEGIN 1 */` 里加 ISR）

ISR 只负责把唤醒事件交给 HAL 清标志。恢复时钟不做在这里——放到 `WFI` 返回后的任务上下文里做。

```c
/* RTC 闹钟(EXTI 线 17)：把 Stop 唤醒事件交给 HAL 清标志，
 * 真正的恢复动作在 bsp_lowpower.c 的 WFI 返回之后执行（任务上下文）。 */
extern RTC_HandleTypeDef hrtc;
void RTC_Alarm_IRQHandler( void )
{
    HAL_RTC_AlarmIRQHandler( &hrtc );
}
```

### 文件 4：`Core/Src/main.c`（三处改动）

**① 头文件区**（`/* USER CODE BEGIN Includes */` 里，和 S5 已有的 include 放一起）：

```c
#include "bsp_lowpower.h"
```

**② `main()` 里、调度器启动前**（紧跟 `BSP_UART_Init( UART_BAUD );` 之后，`xTaskCreate` 之前）：

```c
  BSP_LP_Init();                /* RTC 闹钟时钟源 + EXTI17, 供采集任务进 Stop */
```

> 顺序要求：`Param_Load()` → `BSP_ADC_Init()` → `BSP_UART_Init()` → `BSP_LP_Init()` → 创建任务 → `vTaskStartScheduler()`。
> RTC 是任务期间才用的，调度器起来之前初始化好即可。

**③ `Dht11Task()` 循环末尾**：把 S5 那一句 `vTaskDelay( pdMS_TO_TICKS( period ) );` **整行替换**成下面这段（位置就在两次 `xQueueSend` 之后）：

```c
        /* 周期来自 Flash 参数, 上位机/Modbus 可改, 下次循环生效。
         * 整秒部分进 Stop + RTC 闹钟, 零头用 vTaskDelay 补
         * (F1 的 RTC 闹钟只有时/分/秒, 做不到亚秒唤醒)。 */
        uint32_t period = Param_GetPeriodMs();
        uint32_t sec    = period / 1000U;
        uint32_t rem    = period % 1000U;

        if( sec > 0U )
        {
            ( void ) BSP_LP_EnterStopSec( sec );
        }
        if( rem > 0U )
        {
            vTaskDelay( pdMS_TO_TICKS( rem ) );
        }
```

举例：默认 `period = 2000ms` → `sec = 2, rem = 0` → 睡 2 秒整；若上位机把周期改成 2500ms → 睡 2 秒 + `vTaskDelay( 500ms )`。周期小于 1000ms 时 `sec = 0`，本阶段不进 Stop（DHT11 本来也要求采样间隔 ≥1s）。

---

## S10.4 CMakeLists 追加

在你自己的 `Source_Study/CMakeLists.txt` 的 `target_sources(...)` 里，BSP 那一组追加一行：

```cmake
    Core/BSP/bsp_lowpower.c
```

放在 `Core/BSP/param_storage.c` 后面即可。头文件目录已经包含 `Core/BSP`，不用再加 include path。

编译、烧录（在 `Source_Study` 目录的 PowerShell 里）：

- `cmake --build --preset Debug`
- `arm-none-eabi-objcopy -O binary build\Debug\Source_Study.elf build\Debug\firmware.bin`
- ST-Link 直接烧 elf（ST-Link + OpenOCD：`openocd -f interface/stlink.cfg -f target/stm32f1x.cfg -c "program build/Debug/Source_Study.elf verify reset exit"`），或用 STM32CubeProgrammer GUI。

> 本阶段**不涉及 IAP**，所以现在 elf 仍烧在 `0x08000000`；S12 完成 App 基址改成 `0x08008000` 后，再按 S13 的注意事项烧。

---

## S10.5 这段代码的运行逻辑（为什么要这么写）

按顺序记住 **5 步**：

1. **算绝对时刻、设闹钟**：`GetTime()` + `GetDate()` 必须成对调用（F1 的影子寄存器机制，只读时间不读日期会拿到旧值），把"现在几点"换算成从 0 点起的秒数 `absSec`，再加 `sec`，拆成时/分/秒写进 `RTC_ALARM_A`。`HAL_RTC_SetAlarm_IT()` 顺带打开 EXTI17。
2. **关时钟**：关 ADC1 / USART1 / DMA1 / FSMC 的水龙头。Stop 不丢寄存器内容，醒来开水龙头就能接着用，不需要重新初始化外设。GPIOC/GPIOF 设模拟输入，掐掉悬空引脚的翻转电流。
3. **清唤醒标志 + WFI**：`__HAL_PWR_CLEAR_FLAG( PWR_FLAG_WU )` 清掉上次的唤醒记录，否则可能"刚睡就醒"；`HAL_PWR_EnterSTOPMode(..., PWR_STOPENTRY_WFI )` 置 `SLEEPDEEP=1` 并执行 WFI，CPU 停在这一行。**WFI 后面的代码只有被中断唤醒后才执行**。
4. **恢复时钟**：闹钟经 EXTI17 触发 `RTC_Alarm_IRQHandler()`，ISR 返回后从 WFI 后面继续。第一件事 `SystemClock_Config()` 重新开 HSE、锁 PLL、设 Flash 等待周期，把 72MHz 找回来；**然后**才开 ADC1 / DMA1 / USART1 / FSMC 时钟。顺序反了，串口会乱码。
5. **关闹钟中断 + 清三个标志**：`RTC_IT_ALRA` 关中断、`RTC_FLAG_ALRAF` 清 RTC 闹钟标志、`__HAL_RTC_ALARM_EXTI_CLEAR_FLAG()` 清 EXTI 标志。漏一个就可能"醒一次被叫两次"。

四种睡法的取舍（为什么选 Stop）：

| 模式 | CPU | 时钟 | SRAM/寄存器 | 醒来 |
|---|---|---|---|---|
| Run | 跑 | 全开 | 保留 | — |
| Sleep | 停 | 外设还开着 | 保留 | 任意中断 |
| **Stop** | 停 | **全停** | **保留** | RTC/按键等特定中断，从 WFI 后继续 |
| Standby | 停 | 全停且断电 | **丢失** | 等于复位，程序从头跑 |

采样任务睡到一半要"原地接着跑"，只有 Stop 满足。

---

## S10.6 验证清单（逐项打勾）

- [ ] 上电后 LCD 仍显示三行读数 + 状态行 + 计数行；不是白屏、不乱码。
- [ ] 默认周期 2 秒：串口助手每 2 秒收到一帧 18 字节 `0x01` 上报帧，连续 10 分钟不丢帧、不乱码。
- [ ] 闹钟确实在走：把周期改成 2500ms，上报间隔变成"睡 2 秒 + 补 500ms"，约 2.5 秒一帧。
- [ ] 转电位器、手捂 DHT11，读数正常变化；Stop 醒来后外设没"死掉"。
- [ ] 关掉本阶段代码（注释 `BSP_LP_EnterStopSec()` 那行）对比：功能一样，但电流明显更大 → 证明真的进了 Stop。
- [ ] 故意注释掉 `SystemClock_Config()` 看一次"醒来串口乱码/延时变慢"，再恢复。亲眼见过一次就不会漏。
- [ ] 电流实测表（**自己量完填，不要抄数字**）：

| 状态 | 测量方法 | 电流 |
|---|---|---|
| 优化前（运行 + `vTaskDelay` 空转） | 万用表串在 3.3V 供电回路 | \_\_\_\_ mA |
| Stop（RTC 闹钟 2s） | 同上，采样间隔内读平均 | \_\_\_\_ μA |
| 唤醒瞬间峰值 | 示波器 + 采样电阻 | \_\_\_\_ mA |

---

## S10.7 常见坑

| 现象 | 原因 / 处理 |
|---|---|
| **RTC 时间不走、闹钟不响** | 没开 PWR/BKP 时钟、没调 `HAL_PWR_EnableBkUpAccess()` 解备份域写保护，或忘了 `__HAL_RCC_RTC_ENABLE()`。 |
| **无 LSE 晶振** | `HAL_RCC_OscConfig(LSE)` 会等超时（开机慢 2 秒左右）后回退 LSI；LSI 精度差，2 秒可能偏成 2.1 秒以上，属正常取舍。 |
| **闹钟只有秒级** | F1 RTC 闹钟寄存器只有时/分/秒，没有亚秒字段；做不到 500ms 唤醒。整秒进 Stop，零头 `vTaskDelay` 补。 |
| **`xTaskGetTickCount()` 不含睡眠时间** | Stop 期间 SysTick 和 TIM1 时基都停，tick 不累计睡眠时间。本项目只把它当显示时间戳，有累计偏差可接受；要精确定时不能依赖它。 |
| **醒来串口乱码 / 定时全乱** | 漏了 `SystemClock_Config()`，或把它写在外设时钟恢复之后。**必须先重建 72MHz，再开 ADC/DMA/USART1/FSMC。** |
| **刚睡下立刻醒** | `PWR_FLAG_WU` 没清，或被上次的唤醒标志误触发。 |
| **醒一次被处理两次** | 闹钟中断没关、`RTC_FLAG_ALRAF` 或 EXTI 标志没清干净；三件事都要做。 |
| **读到的时间一直是旧值** | 只调了 `HAL_RTC_GetTime()`，漏了 `HAL_RTC_GetDate()`，影子寄存器没解锁。 |
| **FreeRTOS 一跑就挂** | RTC 闹钟中断优先级数值必须 ≥5（这里设 5）；中断里不要调非 `FromISR` 的 FreeRTOS API。 |
| **想要真正的亚秒低功耗** | 本芯片做不到；也可用 LPTIM/外部 RTC 芯片另做，但本项目范围外。 |
| **standby 后程序从头跑** | Standby 丢 SRAM 等于复位；要"原地继续"必须用 Stop。 |

---

## S10.8 完成判定 + 下一步

**完成判定**：合上资料能默写出 `BSP_LP_EnterStopSec()` 的五步（设闹钟 → 关时钟 → 清 WU 标志进 Stop → 重建时钟 + 开时钟 → 关闹钟清三个标志）；2 秒周期正常采样、LCD 正常刷新、串口正常上报；电流表三项是你自己测出来的数字。

**下一步**：进入 **S11 FreeRTOS 裁剪 + 安全钩子**（关掉没用的内核模块、堆 12KB→8KB、栈溢出/堆失败点灯停机，用 `arm-none-eabi-size` 自己填对比表）。再往后是 **S12 IAP** 和 **S13 整机联调**。
