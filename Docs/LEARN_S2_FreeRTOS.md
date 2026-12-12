# S2　FreeRTOS 骨架：三任务并发 + heap_4 + 中断优先级验证

> 当前 `Source_Study` 已整理到 S4。回顾 S2 时先看 [S1～S4 学习路线](LEARN_S1-S4_学习路线.md) 中的新旧命名对照；本章点灯/切背光是 S2 验证行为。S4 的 UART 占位任务只计数，LCD 由显示任务初始化，不再自动切背光。代码示例注释使用英文，中文表格解释参数和调度原理。

> **本阶段依赖上一阶段已完成**：必须先完成 S1（CubeMX 最小系统：72MHz、TIM1 作 HAL 时基、EXTI 优先级 6、LED/按键可用、ST-Link 直插电脑 USB 调试可用）。如果 S1 的验证清单还有没打勾的，先回去补完再往下走——S2 会直接踩到 S1 留下的两个"坑位"：SysTick 和中断优先级。

## S2.0 这一关的目标

在 S1 的裸机工程上，引入原生 FreeRTOS（不是 CubeMX 的 Middlewares 版本），把原来一个 `while(1)` 超级循环拆成三个并发任务：

| 任务名 | 优先级 | 栈 | 本阶段行为 | 以后演进成 |
|---|---|---|---|---|
| `App_SensorTask` | 3 | 256 字（1KB） | 每 1000ms 翻转 LED0 | DHT11 + ADC 采样任务 |
| `App_LcdTask` | 2 | 256 字（1KB） | 每 500ms 翻转 LED1 | LCD 刷新任务 |
| `App_UartTask` | 4 | 256 字（1KB） | 每 2000ms 翻转背光 + 串口打印占位 | 协议解析 + Modbus 从站 |

这一关真正要建立的三个概念：

1. **SysTick 归 FreeRTOS，HAL 时基归 TIM1**（S1 已经把 TIM1 选好了，这里验证为什么）；
2. **抢占式调度 + 不同 `vTaskDelay` 周期 = 看起来"同时"在跑**；
3. **中断优先级分层**：数值 ≥5 的中断才允许调 `xxxFromISR`（S1 的 EXTI 已设为 6）。

## S2.1 硬件怎么接

和 S1 完全一样，不需要新增任何线：

| 对象 | 接法 | 本阶段状态 |
|---|---|---|
| ST-Link | SWDIO / SWCK / GND / 3.3V → 板载调试排针，直插电脑 USB | 已可用 |
| 板载 USB | 接 PC 供电 | 已可用 |
| LED0 / LED1 | PB5 / PE5，高电平点亮 | 三个任务轮流翻转 |
| LCD 背光 | PB0，高电平亮 | 本阶段当"第三个可视化指示灯" |
| 按键 KEY_UP / KEY0 / KEY1 | PA0 / PE3 / PE4 | 沿用 S1 的 EXTI 回调，优先级 6 |
| LCD 模块 / DHT11 模块 | 先不插 | S3 / S4 才用 |

## S2.2 `Third_Party/FreeRTOS` 目录怎么放

### 2.2.1 目录结构

在你的 `Source_Study` 工程根目录下建出下面这个结构（**内核源码不手敲**，从 FreeRTOS 官方包或原工程 `Source/Third_Party/FreeRTOS/` 复制到同名位置）：

```text
Source_Study/
├── CMakeLists.txt                       ← 本阶段要追加 source / include
├── FreeRTOSConfig.h                     ← ❌ 不要放这里（根目录不参与查找）
└── Third_Party/
    └── FreeRTOS/
        ├── FreeRTOSConfig.h             ← ✅ 放这里，整份手敲（见 S2.3）
        ├── tasks.c                      ← 官方内核，复制，不手敲
        ├── queue.c                      ← 官方内核，复制，不手敲
        ├── list.c                       ← 官方内核，复制，不手敲
        ├── timers.c                     ← 官方内核，复制但不参与编译（S11 详述）
        ├── event_groups.c               ← 同上
        ├── stream_buffer.c              ← 同上
        ├── croutine.c                   ← 同上
        ├── include/                     ← 官方头文件目录：FreeRTOS.h / task.h / queue.h / ...
        └── portable/
            └── ARM_CM3/
                ├── port.c               ← GCC 移植层，复制，不手敲
                ├── portmacro.h          ← 移植头文件，复制
                └── MemMang/
                    └── heap_4.c         ← 内存管理，复制，不手敲
```

**必须参与编译的最小集合**：`tasks.c`、`queue.c`、`list.c`、`portable/ARM_CM3/port.c`、`portable/ARM_CM3/MemMang/heap_4.c`。本工程将官方包的 GCC 移植文件整理到这个目录；若从官方发行包复制，来源通常是 `portable/GCC/ARM_CM3` 和 `portable/MemMang`。其余 `.c` 可以保留，不加入 `CMakeLists.txt` 就不会进固件。

### 2.2.2 为什么内核源码"复制不手敲"

- `tasks.c` / `queue.c` / `list.c` / `port.c` / `heap_4.c` 是 FreeRTOS V11.1.0（LTS）官方发行版文件，合计几千行，属于第三方代码。学习方法是**读 + 改配置 + 调 API**，不是逐字重抄。
- `FreeRTOSConfig.h` 是**你自己工程的配置文件**，必须整份手敲——它决定内核裁剪、堆大小、时钟、中断优先级，是整个移植的灵魂。
- 同理 `main.c` 是业务逻辑，整份手敲；`stm32f1xx_it.c` 只需要做"删除三个 handler"的小手术。

### 2.2.3 为什么不能用 `portable/RVDS`

`portable/RVDS` 是给 **Keil / ARMCC（RealView）** 用的移植层，里面的上下文切换是 ARMCC 汇编语法；我们的工具链是 **CMake + Ninja + arm-none-eabi-gcc**，必须选择官方 `portable/GCC/ARM_CM3` 中的实现，放到本工程的 `portable/ARM_CM3`。目录名可以整理，里面的汇编必须适配实际编译器。

同理：不要从 CubeMX 的 `Middlewares/Third_Party/FreeRTOS` 拷配置过来——CubeMX 每次 GENERATE CODE 会清空 `Middlewares/`；我们的用户自管源码一律放 `Third_Party/`。

## S2.3 `FreeRTOSConfig.h`（整份手敲）

文件路径：`Source_Study/Third_Party/FreeRTOS/FreeRTOSConfig.h`。下面使用当前工程的配置值，注释为英文；参数含义见代码后的中文表格。当前实际移植目录是 `portable/ARM_CM3`，路径以磁盘为准：

```c
#ifndef FREERTOS_CONFIG_H
#define FREERTOS_CONFIG_H

/* ==========================================================================
 * FreeRTOS Kernel V11.1.0 configuration.
 * Target: STM32F103ZETx / Cortex-M3 / GCC / heap_4 / dynamic allocation.
 *
 * 1. Keep this project-owned configuration outside CubeMX Middlewares.
 * 2. port.c owns SVC_Handler, PendSV_Handler, and SysTick_Handler through
 *    the mappings below. Remove duplicate CubeMX handlers after regeneration.
 * 3. Interrupts calling FreeRTOS FromISR APIs must have a logical priority
 *    of 5..15. Priorities 0..4 must never call those APIs.
 * ==========================================================================
 */

/* ---------- Core configuration ----------
 * Use the fixed project clock here: SystemCoreClock is not declared when
 * port.c first includes this configuration.
 */
#define configCPU_CLOCK_HZ                       ( 72000000UL )
#define configTICK_RATE_HZ                       ( ( TickType_t ) 1000 )
#define configMAX_PRIORITIES                     ( 5 )   /* Idle=0, LCD=2, sensor=3, UART=4. */
#define configMINIMAL_STACK_SIZE                 ( ( uint16_t ) 128 )
#define configMAX_TASK_NAME_LEN                  ( 16 )
/* V11.1.0: do not also define the legacy configUSE_16_BIT_TICKS option. */
#define configTICK_TYPE_WIDTH_IN_BITS            ( TICK_TYPE_WIDTH_32_BITS )
#define configUSE_PREEMPTION                     1
#define configIDLE_SHOULD_YIELD                  1
#define configUSE_TASK_NOTIFICATIONS             1
#define configTASK_NOTIFICATION_ARRAY_ENTRIES    1
/* S4 uses one owner per peripheral and no mutexes, semaphores, or timers. */
#define configUSE_MUTEXES                        0
#define configUSE_RECURSIVE_MUTEXES              0
#define configUSE_COUNTING_SEMAPHORES            0
#define configUSE_QUEUE_SETS                     0
#define configUSE_TIMERS                         0
/* #define configTIMER_TASK_PRIORITY  ... */  /* Unused while timers are disabled. */
/* #define configTIMER_QUEUE_LENGTH   ... */
/* #define configTIMER_TASK_STACK_DEPTH ... */

/* ---------- Co-routines ---------- */
#define configUSE_CO_ROUTINES                    0
#define configMAX_CO_ROUTINE_PRIORITIES          ( 2 )

/* ---------- Application hooks ---------- */
#define configUSE_IDLE_HOOK                      0
#define configUSE_TICK_HOOK                      0
#define configUSE_DAEMON_TASK_STARTUP_HOOK       0
#define configCHECK_FOR_STACK_OVERFLOW           2   /* Check stack markers at switches. */
#define configUSE_MALLOC_FAILED_HOOK             1   /* Report allocation failure. */

/* ---------- Optional runtime statistics ---------- */
#define configGENERATE_RUN_TIME_STATS            0

/* ---------- Tickless idle ---------- */
#define configUSE_TICKLESS_IDLE                  0

/* ---------- Memory: heap_4 with dynamic allocation ---------- */
#define configSUPPORT_STATIC_ALLOCATION          0
#define configSUPPORT_DYNAMIC_ALLOCATION         1
#define configAPPLICATION_PROVIDES_cOutputBuffer 0
/* Includes three application stacks, their TCBs, and the idle task.
 * Measure heap and stack headroom before changing these sizes. */
#define configTOTAL_HEAP_SIZE                    ( ( size_t ) ( 8U * 1024U ) )
#define configAPPLICATION_ALLOCATED_HEAP         0

/* ---------- Interrupt priorities ----------
 * STM32F1 implements four priority bits. SysTick and PendSV use priority 15.
 * BASEPRI = 0x50 masks logical priorities 5..15 inside kernel critical sections.
 * Higher-urgency interrupts (0..4) remain enabled and must not call FreeRTOS.
 */
#define configPRIO_BITS                          4
#define configLIBRARY_LOWEST_INTERRUPT_PRIORITY  15
#define configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY  5
#define configKERNEL_INTERRUPT_PRIORITY          ( configLIBRARY_LOWEST_INTERRUPT_PRIORITY  << ( 8 - configPRIO_BITS ) )
#define configMAX_SYSCALL_INTERRUPT_PRIORITY     ( configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY << ( 8 - configPRIO_BITS ) )

/* ---------- Optional APIs ----------
 * Keep the APIs used by S4 and the existing later-stage examples.
 * Task notification APIs are controlled by configUSE_TASK_NOTIFICATIONS. */
#define INCLUDE_vTaskPrioritySet                 0
#define INCLUDE_uxTaskPriorityGet                0
#define INCLUDE_vTaskDelete                      0
#define INCLUDE_vTaskSuspend                     0
#define INCLUDE_vTaskDelayUntil                  0
#define INCLUDE_vTaskDelay                       1
#define INCLUDE_xTaskGetSchedulerState           1
#define INCLUDE_xTaskGetCurrentTaskHandle        0
#define INCLUDE_uxTaskGetStackHighWaterMark      1
#define INCLUDE_xTaskGetIdleTaskHandle           0
#define INCLUDE_eTaskGetState                    0
#define INCLUDE_xTimerPendFunctionCall           0
#define INCLUDE_xTaskAbortDelay                  0
#define INCLUDE_xTaskGetHandle                   0
#define INCLUDE_xQueueGetMutexHolder             0
#define INCLUDE_xSemaphoreGetMutexHolder         0
#define INCLUDE_xTaskGetApplicationTaskTag       0
#define INCLUDE_xTaskResumeFromISR               0
#define INCLUDE_xTaskGetTickCount                1
#define INCLUDE_xTaskGetTickCountFromISR         0
#define INCLUDE_xTaskCatchUpTicks                0
#define INCLUDE_xTaskResume                      0

/* ---------- Cortex-M optimized ready-task selection ---------- */
#define configUSE_PORT_OPTIMISED_TASK_SELECTION  1

/* ---------- Assertions: halt at the failure site ---------- */
#ifndef configASSERT
    #define configASSERT( x )                                        \
        do {                                                          \
            if( ( x ) == 0 ) {                                        \
                taskDISABLE_INTERRUPTS();                             \
                for( ;; ) { }                                         \
            }                                                         \
        } while( 0 )
#endif

/* ---------- CMSIS exception mappings ----------
 * port.c supplies these handlers. Do not define duplicates in stm32f1xx_it.c.
 */
#define vPortSVCHandler       SVC_Handler
#define xPortPendSVHandler    PendSV_Handler
#define xPortSysTickHandler   SysTick_Handler

#endif /* FREERTOS_CONFIG_H */
```

### 关键宏逐条解释（以源码实际值为准）

| 宏 | 源码实际值 | 为什么是这个值 |
|---|---|---|
| `configUSE_PREEMPTION` | `1` | 抢占式调度：高优先级任务就绪就立刻抢走 CPU。三个任务优先级 2/3/4 才有意义 |
| `configCPU_CLOCK_HZ` | `72000000UL` | 必须写常量，**不能写 `SystemCoreClock`**：本文件在 `port.c` 引入 CMSIS 头之前被解析，那时 `SystemCoreClock` 还没声明 |
| `configTICK_RATE_HZ` | `1000` | 1ms 一个 tick，`pdMS_TO_TICKS(500)` 正好 500 次 tick，闪灯频率直观 |
| `configMAX_PRIORITIES` | `5` | 合法优先级 0~4；0 是空闲任务，我们只用 2/3/4。设太大只会浪费就绪表内存 |
| `configMINIMAL_STACK_SIZE` | `128` 字 | 空闲任务栈；1 字 = 4 字节 |
| `configTICK_TYPE_WIDTH_IN_BITS` | `TICK_TYPE_WIDTH_32_BITS` | V11.1.0 **互斥**宏：只能留它，不能再定义老版本的 `configUSE_16_BIT_TICKS`，否则编译报错 |
| `configUSE_TASK_NOTIFICATIONS` | `1` | 任务通知，轻量信号量；`xTaskGetSchedulerState` 等 API 在串口驱动里要用 |
| `configUSE_MUTEXES` 等 4 个 | `0` | 单发送者/单消费者，没有并发写，关掉省 Flash（S11 展开） |
| `configUSE_TIMERS` | `0` | 不用软件定时器，`timers.c` 不参与链接 |
| `configUSE_CO_ROUTINES` | `0` | 不用协程，`croutine.c` 不参与链接 |
| `configCHECK_FOR_STACK_OVERFLOW` | `2` | 栈末标记检查（方法 2），溢出时进 `vApplicationStackOverflowHook`，S11 细讲 |
| `configUSE_MALLOC_FAILED_HOOK` | `1` | `pvPortMalloc` 失败时进钩子，而不是静默返回 NULL |

> ⚠️ 这两个宏是 `1/2` 时，**必须实现** `vApplicationStackOverflowHook()` 和 `vApplicationMallocFailedHook()`，否则链接阶段报 `undefined reference`。把下面这段放进 `main.c` 的 `/* USER CODE BEGIN 4 */` 区（S11 会详细讲原理）：
>
> ```c
> void vApplicationStackOverflowHook( TaskHandle_t xTask, char *pcTaskName )
> {
>   ( void ) xTask; ( void ) pcTaskName;
>   __disable_irq();
>   HAL_GPIO_WritePin( LED0_GPIO_Port, LED0_Pin, GPIO_PIN_SET );
>   HAL_GPIO_WritePin( LED1_GPIO_Port, LED1_Pin, GPIO_PIN_SET );
>   for( ;; ) { }
> }
>
> void vApplicationMallocFailedHook( void )
> {
>   __disable_irq();
>   HAL_GPIO_WritePin( LED0_GPIO_Port, LED0_Pin, GPIO_PIN_SET );
>   HAL_GPIO_WritePin( LED1_GPIO_Port, LED1_Pin, GPIO_PIN_SET );
>   for( ;; ) { }
> }
> ```
| `configTOTAL_HEAP_SIZE` | `8U * 1024U` | heap_4 的总堆；3 个任务约 3.4KB、2 个队列约 0.3KB，留余量 |
| `configSUPPORT_DYNAMIC_ALLOCATION` | `1` | 全动态：`xTaskCreate` / `xQueueCreate` 从堆里分配 |
| `configSUPPORT_STATIC_ALLOCATION` | `0` | 不用静态分配，省掉两个 `vApplicationGet*Memory` 回调 |
| `configPRIO_BITS` | `4` | Cortex-M3 只实现优先级高 4 位（16 级） |
| `configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY` | `5` | **逻辑优先级** 5 是从中断里调 `xxxFromISR` 的门限 |
| `configMAX_SYSCALL_INTERRUPT_PRIORITY` | `5 << (8-4) = 0x50` | 上面那个宏左移 4 位后的**硬件值**，给 `port.c` 的 `basepri` 用 |
| `configKERNEL_INTERRUPT_PRIORITY` | `15 << (8-4) = 0xF0` | SysTick/PendSV 用最低优先级；SVC 不由这个值统一设置 |
| `INCLUDE_vTaskDelay` | `1` | 三个任务都要用，必须为 1 |
| `INCLUDE_xTaskGetTickCount` | `1` | 取系统节拍，打印/时间戳用 |
| `INCLUDE_xTaskGetSchedulerState` | `1` | 判断调度器是否已启动，防止中断里提前调 API |
| `INCLUDE_uxTaskGetStackHighWaterMark` | `1` | 调试时读栈余量，用来调 `TASK_STACK_DEPTH` |
| 其余 `INCLUDE_*` | `0` | 不用的 API 不编译，省 Flash（S11 展开） |
| `configUSE_PORT_OPTIMISED_TASK_SELECTION` | `1` | Cortex-M 的 `CLZ` 指令查表选就绪任务，O(1) |
| `configASSERT` | 关中断死循环 | 参数非法时直接冻板，调试器一暂停就知道断在哪 |
| 末尾 3 个 `#define` | 映射到 `SVC_Handler` 等 | 把 `port.c` 的 handler 换成 CMSIS 名字，**代价是 `stm32f1xx_it.c` 的同名函数必须删** |

## S2.4 给 `stm32f1xx_it.c` 做小手术

打开 `Source_Study/Core/Src/stm32f1xx_it.c`，把下面三个空函数**整段删掉或注释掉**（原工程就是把它们包在 `/* ... */` 里）：

```c
/* Remove duplicate handlers to avoid multiple-definition linker errors:
 *   void SVC_Handler(void)      { }
 *   void PendSV_Handler(void)   { }
 *   void SysTick_Handler(void)  { }
 * FreeRTOSConfig.h maps vPortSVCHandler, xPortPendSVHandler, and
 * xPortSysTickHandler from port.c to these CMSIS names. */
```

删完后确认这个文件里还有 `EXTI0_IRQHandler` / `EXTI3_IRQHandler` / `EXTI4_IRQHandler` / `TIM1_UP_IRQHandler`，并且分别调用 `HAL_GPIO_EXTI_IRQHandler(...)` / `HAL_TIM_IRQHandler(&htim1)`。**只有那三个系统异常 handler 归 FreeRTOS，外设中断仍由 `it.c` 管。**

> ⚠️ CubeMX 每次重新 GENERATE CODE 会把这三个空函数加回来。重生成后要再删一次，这是本工程 recurring 的坑。

## S2.5 CMakeLists.txt 追加（工程名 `Source_Study`）

S1 的 `CMakeLists.txt` 里有一行占位注释：

```cmake
# Add project-owned sources here in later stages.
```

把它替换成下面这段（**精确追加**，路径大小写按实际目录）：

```cmake
# Keep project-owned FreeRTOS sources outside CubeMX Middlewares.
target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    Third_Party/FreeRTOS/tasks.c
    Third_Party/FreeRTOS/queue.c
    Third_Party/FreeRTOS/list.c
    # Enable optional modules and their configuration only when needed.
    # Third_Party/FreeRTOS/timers.c
    # Third_Party/FreeRTOS/event_groups.c
    # Third_Party/FreeRTOS/stream_buffer.c
    # Third_Party/FreeRTOS/croutine.c
    # heap_4 supports coalescing adjacent free blocks.
    Third_Party/FreeRTOS/portable/ARM_CM3/MemMang/heap_4.c
    # GCC Cortex-M3 port; do not use the RVDS/ARMCC port.
    Third_Party/FreeRTOS/portable/ARM_CM3/port.c
)
```

再在 `target_include_directories` 里追加这三行（前两行是内核头与移植头，第三行是让 `#include "FreeRTOSConfig.h"` 能找到配置文件）：

```cmake
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
    Third_Party/FreeRTOS/include                  # FreeRTOS.h / task.h / queue.h ...
    Third_Party/FreeRTOS/portable/ARM_CM3         # portmacro.h
    Third_Party/FreeRTOS                          # FreeRTOSConfig.h
)
```

> `Core/Inc`、`Drivers/...` 已由 `cmake/stm32cubemx` 以 INTERFACE 方式提供，**不要重复加**。

VS Code 的 IntelliSense 如果还报 `FreeRTOS.h` 找不到，在 `.vscode/c_cpp_properties.json` 的 `includePath` 里同步加上（文件不存在就新建，路径按你本机实际调整）：

```json
{
  "configurations": [
    {
      "name": "STM32",
      "includePath": [
        "${workspaceFolder}/Core/Inc",
        "${workspaceFolder}/Drivers/STM32F1xx_HAL_Driver/Inc",
        "${workspaceFolder}/Drivers/CMSIS/Device/ST/STM32F1xx/Include",
        "${workspaceFolder}/Drivers/CMSIS/Include",
        "${workspaceFolder}/Third_Party/FreeRTOS/include",
        "${workspaceFolder}/Third_Party/FreeRTOS/portable/ARM_CM3",
        "${workspaceFolder}/Third_Party/FreeRTOS"
      ],
      "defines": ["STM32F103xE", "USE_HAL_DRIVER"],
      "compilerPath": "arm-none-eabi-gcc",
      "cStandard": "c11"
    }
  ],
  "version": 4
}
```

## S2.6 `main.c`（整份可敲）

在 S1 那份 `main.c` 的基础上，加入 FreeRTOS 头文件、三个任务、任务创建和调度器启动。**整份替换** `Source_Study/Core/Src/main.c`：

```c
#include "main.h"

/* --------------------------------------------------------------------------
 * S2: use the native FreeRTOS kernel.
 * Include FreeRTOS.h before task.h.
 * ------------------------------------------------------------------------ */
#include "FreeRTOS.h"
#include "task.h"

/* Private function prototypes. */
void SystemClock_Config(void);
static void MX_GPIO_Init(void);

static void App_SensorTask(void *p_argument); /* Toggle LED0 every 1000 ms. */
static void App_LcdTask(void *p_argument);    /* Toggle LED1 every 500 ms. */
static void App_UartTask(void *p_argument);   /* Toggle the backlight every 2000 ms. */

/* Stack depth is in words, not bytes: 256 words = 1024 bytes.
 * Measure headroom before adding stack-intensive formatting calls. */
#define TASK_STACK_DEPTH        256U

/* Higher numbers mean higher task priority; legal values are 0..4.
 * Priority 0 is used by the idle task. */
#define DHT11_TASK_PRIO         3U
#define UART_TASK_PRIO          4U
#define LCD_TASK_PRIO           2U

/* --------------------------------------------------------------------------
 * Initialize hardware, create three tasks, then start the scheduler.
 * A successful scheduler start never returns; handle failure below.
 *
 * TIM1 supplies the HAL tick; SysTick supplies the FreeRTOS tick.
 * ------------------------------------------------------------------------ */
int main(void)
{
  /* Initialize HAL, including its TIM1 time base. */
  HAL_Init();

  /* System clock: HSE 8 MHz -> PLL x9 -> 72 MHz. */
  SystemClock_Config();

  /* Configure LEDs, key interrupts, backlight, and the DHT11 data pin. */
  MX_GPIO_Init();

  /* Active-high LEDs: RESET turns them off. */
  HAL_GPIO_WritePin(LED0_GPIO_Port, LED0_Pin, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(LED1_GPIO_Port, LED1_Pin, GPIO_PIN_RESET);

  /* Use the backlight as the third task indicator in S2 only. */
  HAL_GPIO_WritePin(LCD_BL_GPIO_Port, LCD_BL_Pin, GPIO_PIN_RESET);

  /* Idle high; the S4 driver switches between input and open-drain output. */
  HAL_GPIO_WritePin(DHT11_DATA_GPIO_Port, DHT11_DATA_Pin, GPIO_PIN_SET);

  /* Allocate task stacks and control blocks from heap_4 before scheduling. */
  if (xTaskCreate(App_SensorTask, "sensor", TASK_STACK_DEPTH, NULL, DHT11_TASK_PRIO, NULL) != pdPASS)
  {
    Error_Handler();
  }
  if (xTaskCreate(App_LcdTask, "lcd", TASK_STACK_DEPTH, NULL, LCD_TASK_PRIO, NULL) != pdPASS)
  {
    Error_Handler();
  }
  if (xTaskCreate(App_UartTask, "uart", TASK_STACK_DEPTH, NULL, UART_TASK_PRIO, NULL) != pdPASS)
  {
    Error_Handler();
  }

  /* Start task scheduling; normal execution never returns here. */
  vTaskStartScheduler();

  /* A return means scheduler startup failed. */
  Error_Handler();
}

/* --------------------------------------------------------------------------
 * S2 sensor-task placeholder: toggle LED0, then block for 1000 ms.
 * vTaskDelay() is relative and allows other tasks to run.
 * ------------------------------------------------------------------------ */
static void App_SensorTask(void *p_argument)
{
  (void)p_argument;

  for (;;)
  {
    HAL_GPIO_TogglePin(LED0_GPIO_Port, LED0_Pin);
    vTaskDelay( pdMS_TO_TICKS( 1000U ) );
  }
}

/* --------------------------------------------------------------------------
 * S2 display-task placeholder: toggle LED1, then block for 500 ms.
 * Observe a different toggle rate from the sensor task.
 * ------------------------------------------------------------------------ */
static void App_LcdTask(void *p_argument)
{
  (void)p_argument;

  for (;;)
  {
    HAL_GPIO_TogglePin(LED1_GPIO_Port, LED1_Pin);
    vTaskDelay( pdMS_TO_TICKS( 500U ) );
  }
}

/* --------------------------------------------------------------------------
 * S2 UART-task placeholder: toggle the backlight every 2000 ms.
 * Enable printing only after a UART output path is implemented.
 * ------------------------------------------------------------------------ */
static void App_UartTask(void *p_argument)
{
  uint32_t loop_count = 0U;

  (void)p_argument;

  for (;;)
  {
    ++loop_count;

    /* Printing placeholder; requires a working UART output implementation:
     * printf("[uart] loop=%lu\r\n", (unsigned long)loop_count); */
    (void)loop_count;

    HAL_GPIO_TogglePin(LCD_BL_GPIO_Port, LCD_BL_Pin);
    vTaskDelay( pdMS_TO_TICKS( 2000U ) );
  }
}

/* --------------------------------------------------------------------------
 * Configure SYSCLK=72MHz, HCLK=72MHz, PCLK1=36MHz, PCLK2=72MHz.
 * ------------------------------------------------------------------------ */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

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

  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK   | RCC_CLOCKTYPE_SYSCLK |
                               RCC_CLOCKTYPE_PCLK1  | RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV2;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_2) != HAL_OK)
  {
    Error_Handler();
  }
}

/* --------------------------------------------------------------------------
 * Retain S1 pins and set all key interrupts to logical priority 6.
 * This satisfies the priority restriction for future FreeRTOS FromISR calls.
 * ------------------------------------------------------------------------ */
static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};

  __HAL_RCC_GPIOE_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();
  __HAL_RCC_GPIOG_CLK_ENABLE();

  /* Initial levels: LEDs off, backlight off, DHT11 bus idle high. */
  HAL_GPIO_WritePin(LED1_GPIO_Port, LED1_Pin, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(LCD_BL_GPIO_Port, LCD_BL_Pin, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(LED0_GPIO_Port, LED0_Pin, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(DHT11_DATA_GPIO_Port, DHT11_DATA_Pin, GPIO_PIN_SET);

  /* PE3 / PE4: falling-edge key inputs with internal pull-ups. */
  GPIO_InitStruct.Pin  = KEY1_Pin | KEY0_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_IT_FALLING;
  GPIO_InitStruct.Pull = GPIO_PULLUP;
  HAL_GPIO_Init(GPIOE, &GPIO_InitStruct);

  /* PE5: LED1 push-pull output. */
  GPIO_InitStruct.Pin   = LED1_Pin;
  GPIO_InitStruct.Mode  = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull  = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(LED1_GPIO_Port, &GPIO_InitStruct);

  /* PA0: rising-edge KEY_UP input with an internal pull-down. */
  GPIO_InitStruct.Pin  = KEY_UP_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_IT_RISING;
  GPIO_InitStruct.Pull = GPIO_PULLDOWN;
  HAL_GPIO_Init(KEY_UP_GPIO_Port, &GPIO_InitStruct);

  /* PB0 backlight and PB5 LED0: push-pull outputs. */
  GPIO_InitStruct.Pin   = LCD_BL_Pin | LED0_Pin;
  GPIO_InitStruct.Mode  = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull  = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /* PG9: ordinary output here; the S4 driver changes its mode at runtime. */
  GPIO_InitStruct.Pin   = DHT11_DATA_Pin;
  GPIO_InitStruct.Mode  = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull  = GPIO_PULLUP;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(DHT11_DATA_GPIO_Port, &GPIO_InitStruct);

  /* Enable all three key interrupts at logical priority 6. */
  HAL_NVIC_SetPriority(EXTI0_IRQn, 6, 0);
  HAL_NVIC_EnableIRQ(EXTI0_IRQn);
  HAL_NVIC_SetPriority(EXTI3_IRQn, 6, 0);
  HAL_NVIC_EnableIRQ(EXTI3_IRQn);
  HAL_NVIC_SetPriority(EXTI4_IRQn, 6, 0);
  HAL_NVIC_EnableIRQ(EXTI4_IRQn);
}

/* --------------------------------------------------------------------------
 * S1 key callback: toggle LEDs without calling any FreeRTOS API.
 * ------------------------------------------------------------------------ */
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

/* --------------------------------------------------------------------------
 * TIM1 supplies the 1 ms HAL tick; retain this callback.
 * SysTick is supplied by the FreeRTOS port.
 * ------------------------------------------------------------------------ */
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
  if (htim->Instance == TIM1)
  {
    HAL_IncTick();
  }
}

/* Disable interrupts and halt at the failure site. */
void Error_Handler(void)
{
  __disable_irq();
  while (1)
  {
  }
}

/* Required by the enabled stack and allocation failure checks. */
void vApplicationStackOverflowHook(TaskHandle_t task_handle, char *p_task_name)
{
  (void)task_handle;
  (void)p_task_name;
  Error_Handler();
}

void vApplicationMallocFailedHook(void)
{
  Error_Handler();
}
```

完整版已经包含两个 FreeRTOS 错误钩子。若你按前面 S2.3 单独补过钩子，只保留一份定义；不能再重复添加。

### 关于 SysTick / SVC / PendSV 的三条铁律

1. **SysTick 由 FreeRTOS 占用**：`xPortSysTickHandler` 被 `FreeRTOSConfig.h` 重命名为 `SysTick_Handler`，每次 tick 调 `xTaskIncrementTick()`。HAL 的 `HAL_Delay()` 用的是 TIM1 的 `HAL_IncTick()`（S1 配置），两者互不干扰。
2. **SVC / PendSV 归 port.c**：`vPortSVCHandler` → `SVC_Handler` 负责第一次切到任务；`xPortPendSVHandler` → `PendSV_Handler` 负责任务上下文切换。
3. **`stm32f1xx_it.c` 里绝不能重定义这三个函数**：否则链接报 `multiple definition of ...`。CubeMX 重生成会加回来，记得再删（见 S2.4）。

另外，`main.c` 里**不要再调用 `HAL_Delay()` 做任务延时**——任务延时一律用 `vTaskDelay()`，前者会傻等、让不出 CPU。

## S2.7 编译、烧录

```powershell
cd D:\STM32CubeMX-6.11.1-Win\project\Source_Study
cmake --preset Debug
cmake --build --preset Debug
arm-none-eabi-size build\Debug\Source_Study.elf
arm-none-eabi-objcopy -O binary build\Debug\Source_Study.elf build\Debug\firmware.bin
```

- 成功标志：出现 `Linking C executable Source_Study.elf`，且 `arm-none-eabi-size` 的 `text` 比 S1 大约增加 8~12KB（FreeRTOS 内核）。
- 烧录：STM32CubeProgrammer 选 `build\Debug\Source_Study.elf`，或按 S0.4 的 OpenOCD 命令。ST-Link 直插电脑 USB 的调试方式沿用 S1，不用改。

## S2.8 验证清单（全部打勾才进 S3）

- [ ] LED0 每 1 秒翻转一次，LED1 每 0.5 秒翻转一次，LCD 背光每 2 秒翻转一次——三个频率互不干扰，肉眼可见"并发"。
- [ ] 按 KEY_UP，LED0 立刻翻转；按 KEY0 / KEY1，LED1 立刻翻转——按键在 RTOS 下仍可用。
- [ ] `stm32f1xx_it.c` 里 `SVC_Handler` / `PendSV_Handler` / `SysTick_Handler` 已删除或注释，编译无 multiple definition。
- [ ] `MX_GPIO_Init()` 里三个 EXTI 的抢占优先级都是 **6**，不是 0。
- [ ] `vTaskStartScheduler()` 后程序没有掉进 `Error_Handler()`（LED 按节奏闪，不是全灭/全亮死住）。
- [ ] `arm-none-eabi-size` 能跑出数字，RAM 占用里能看到 `configTOTAL_HEAP_SIZE` 的 8KB 痕迹（`bss` 明显比 S1 大）。
- [ ] 调试器里暂停，调用栈能看到 `App_SensorTask` / `App_LcdTask` / `App_UartTask` 三个任务，其中一个在 `vTaskDelay` 里阻塞。

## S2.9 常见坑（先看这里，再翻原工程）

| 现象 | 原因 / 处理 |
|---|---|
| 链接报 `multiple definition of SVC_Handler / PendSV_Handler / SysTick_Handler` | `stm32f1xx_it.c` 里的空 handler 没删；删除或注释三个函数。CubeMX 重生成会加回，要再删 |
| 链接报 `undefined reference to xPortPendSVHandler` 等 | 用了 `portable/RVDS` 而不是 `portable/GCC/ARM_CM3`，或 `port.c` 没加进 `target_sources` |
| 编译报 `configTICK_TYPE_WIDTH_IN_BITS` 与 `configUSE_16_BIT_TICKS` 冲突 | V11.1.0 只能留前者；删掉自己额外加的 `configUSE_16_BIT_TICKS` |
| 编译报 `SystemCoreClock` 未声明 | `configCPU_CLOCK_HZ` 写成了 `SystemCoreClock`；改回常量 `72000000UL` |
| 程序一按键就死（进 `configASSERT` 死循环） | EXTI 优先级还是 0（数值 0 < 5）；改成 6。凡是调 `xxxFromISR` 的中断都必须数值 ≥5 |
| 一启动调度器就进 `Error_Handler()` | 堆太小，`xTaskCreate` 失败；把 `configTOTAL_HEAP_SIZE` 调回 12KB 验证，再逐步降 |
| LED 完全不闪，程序像卡死 | `FreeRTOSConfig.h` 放错路径（放到了工程根目录而不是 `Third_Party/FreeRTOS/`），或 `target_include_directories` 少了第三个路径；`#include "FreeRTOSConfig.h"` 找不到时编译器会报更明确的错 |
| 闪灯频率明显不对（慢 10 倍） | `configCPU_CLOCK_HZ` 与 `configTICK_RATE_HZ` 不匹配；确认是 72MHz / 1000Hz |
| `HAL_Delay()` 在任务里卡住 | 任务里只能用 `vTaskDelay()`；`HAL_Delay()` 依赖 TIM1 滴答但在 RTOS 里会白等 |
| VS Code 报找不到 `FreeRTOS.h` | IntelliSense 的 `includePath` 没配；按 S2.5 的 `c_cpp_properties.json` 加三个路径 |
| `#include "task.h"` 找不到 | `target_include_directories` 少了 `Third_Party/FreeRTOS/include` |

## S2.10 这一关你真正学到的东西

1. **移植边界**：官方内核源码复制、配置文件手敲、业务代码手敲——这就是所有第三方库的正确打开方式。
2. **SysTick 只有一个主人**：HAL 时基挪到 TIM1，SysTick 让给 RTOS，S1 的"看似多余"配置在这里兑现。
3. **调度的可视证据**：三个不同周期的波形 = 三个任务各自 `vTaskDelay` 让出 CPU，抢占式调度自动切换。
4. **中断优先级分层**：逻辑优先级 5 是 `FromISR` API 的门限；S1 的 EXTI=6 在这里才显出意义。
5. **任务堆在运行时使用**：`xTaskCreate` 从 8KB 堆里分配 TCB 和栈；堆不够不会编译报错，所以必须检查返回值，并保留分配失败钩子。

**完成判定**：S2.8 全部打勾 → 回复"下一步"，我展开 **S3：LCD 驱动（FSMC + 字库 + 界面框架）**。

**下一步预告**：S11 会回到 `FreeRTOSConfig.h`，把这一阶段留下的裁剪项（定时器/事件组/互斥量/`INCLUDE_*`）逐条算给你看，并用 `arm-none-eabi-size` 拿出真实体积对比。
