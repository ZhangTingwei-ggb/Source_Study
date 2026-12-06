# S2　FreeRTOS 骨架：三任务并发 + heap_4 + 中断优先级验证

> **本阶段依赖上一阶段已完成**：必须先完成 S1（CubeMX 最小系统：72MHz、TIM1 作 HAL 时基、EXTI 优先级 6、LED/按键可用、ST-Link 直插电脑 USB 调试可用）。如果 S1 的验证清单还有没打勾的，先回去补完再往下走——S2 会直接踩到 S1 留下的两个"坑位"：SysTick 和中断优先级。

## S2.0 这一关的目标

在 S1 的裸机工程上，引入原生 FreeRTOS（不是 CubeMX 的 Middlewares 版本），把原来一个 `while(1)` 超级循环拆成三个并发任务：

| 任务名 | 优先级 | 栈 | 本阶段行为 | 以后演进成 |
|---|---|---|---|---|
| `Dht11Task` | 3 | 256 字（1KB） | 每 1000ms 翻转 LED0 | DHT11 + ADC 采样任务 |
| `LcdTask` | 2 | 256 字（1KB） | 每 500ms 翻转 LED1 | LCD 刷新任务 |
| `UartTask` | 4 | 256 字（1KB） | 每 2000ms 翻转背光 + 串口打印占位 | 协议解析 + Modbus 从站 |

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
            ├── GCC/
            │   └── ARM_CM3/
            │       ├── port.c           ← 官方移植层，复制，不手敲
            │       └── portmacro.h      ← 官方头文件，复制
            └── MemMang/
                └── heap_4.c             ← 官方内存管理，复制，不手敲
```

**必须参与编译的最小集合**：`tasks.c`、`queue.c`、`list.c`、`portable/GCC/ARM_CM3/port.c`、`portable/MemMang/heap_4.c`。其余 `.c` 可以留在目录里，只要 `CMakeLists.txt` 不列它们就不会进固件。

### 2.2.2 为什么内核源码"复制不手敲"

- `tasks.c` / `queue.c` / `list.c` / `port.c` / `heap_4.c` 是 FreeRTOS V11.1.0（LTS）官方发行版文件，合计几千行，属于第三方代码。学习方法是**读 + 改配置 + 调 API**，不是逐字重抄。
- `FreeRTOSConfig.h` 是**你自己工程的配置文件**，必须整份手敲——它决定内核裁剪、堆大小、时钟、中断优先级，是整个移植的灵魂。
- 同理 `main.c` 是业务逻辑，整份手敲；`stm32f1xx_it.c` 只需要做"删除三个 handler"的小手术。

### 2.2.3 为什么不能用 `portable/RVDS`

`portable/RVDS` 是给 **Keil / ARMCC（RealView）** 用的移植层，里面的上下文切换是 ARMCC 汇编语法；我们的工具链是 **CMake + Ninja + arm-none-eabi-gcc**，必须用 `portable/GCC/ARM_CM3`。选错的表现是汇编阶段一堆 `Error: junk at end of line` 或者链接时找不到 `vPortSVCHandler` / `xPortPendSVHandler`。

同理：不要从 CubeMX 的 `Middlewares/Third_Party/FreeRTOS` 拷配置过来——CubeMX 每次 GENERATE CODE 会清空 `Middlewares/`；我们的用户自管源码一律放 `Third_Party/`。

## S2.3 `FreeRTOSConfig.h`（整份手敲）

文件路径：`Source_Study/Third_Party/FreeRTOS/FreeRTOSConfig.h`。下面这份与原工程逐字一致（FreeRTOS Kernel V11.1.0，Cortex-M3 / GCC / heap_4 / 全动态分配），照着敲：

```c
#ifndef FREERTOS_CONFIG_H
#define FREERTOS_CONFIG_H

/* ==========================================================================
 * FreeRTOS Kernel V11.1.0 (LTS) 配置文件
 * 目标: STM32F103ZETx / Cortex-M3 / GCC / heap_4 / 全动态分配
 *
 * !!! 重要 !!!
 * 1. 本文件放在 Third_Party/FreeRTOS/ 下, 不在 Middlewares/。
 *    CubeMX 重新生成工程会清空 Middlewares/ 但不会动 Third_Party/。
 * 2. 配套要求 stm32f1xx_it.c 里 SVC_Handler / PendSV_Handler /
 *    SysTick_Handler 必须删除 (FreeRTOSConfig.h 末尾的宏重映射会
 *    把 port.c 里的 xPortPendSVHandler 变成 PendSV_Handler, 重复定义
 *    会直接链接失败)。CubeMX 重新生成会加回来, 记得再删一次。
 * 3. 凡是要在中断里调 xxxFromISR 的中断, 优先级数值必须 >=
 *    configMAX_SYSCALL_INTERRUPT_PRIORITY 对应的逻辑优先级(5), 即
 *    NVIC_SetPriority(x, 5..15, 0)。数值 0~4 会触发 configASSERT 冻板。
 * ==========================================================================
 */

/* ---------- 基础配置 ----------
 * configCPU_CLOCK_HZ: 写常量 72000000 即可, 不能用 SystemCoreClock 因为
 *                     FreeRTOSConfig.h 在 port.c 引入 CMSIS 头之前被解析,
 *                     彼时 SystemCoreClock 还未声明。
 */
#define configCPU_CLOCK_HZ                       ( 72000000UL )
#define configTICK_RATE_HZ                       ( ( TickType_t ) 1000 )
#define configMAX_PRIORITIES                     ( 5 )   /* 实际只用 0(idle)/2/3/4 */
#define configMINIMAL_STACK_SIZE                 ( ( uint16_t ) 128 )
#define configMAX_TASK_NAME_LEN                  ( 16 )
/* V11.1.0 互斥: 只能保留 configTICK_TYPE_WIDTH_IN_BITS, 不能再设 configUSE_16_BIT_TICKS */
#define configTICK_TYPE_WIDTH_IN_BITS            ( TICK_TYPE_WIDTH_32_BITS )
#define configUSE_PREEMPTION                     1
#define configIDLE_SHOULD_YIELD                  1
#define configUSE_TASK_NOTIFICATIONS             1
#define configTASK_NOTIFICATION_ARRAY_ENTRIES    1
/* 裁剪：本项目没有互斥量/信号量/队列集/软件定时器，
 * 关掉后 queue.c / timers.c 里对应代码不参与编译，Flash 更小。
 * 串口只有 UartTask 一个发送者，LCD 只有 LcdTask 一个使用者，确实不需要锁。 */
#define configUSE_MUTEXES                        0
#define configUSE_RECURSIVE_MUTEXES              0
#define configUSE_COUNTING_SEMAPHORES            0
#define configUSE_QUEUE_SETS                     0
#define configUSE_TIMERS                         0
/* #define configTIMER_TASK_PRIORITY  ... */  /* 随 configUSE_TIMERS=0 失效 */
/* #define configTIMER_QUEUE_LENGTH   ... */
/* #define configTIMER_TASK_STACK_DEPTH ... */

/* ---------- 协程: 关掉, 不用可省 Flash ---------- */
#define configUSE_CO_ROUTINES                    0
#define configMAX_CO_ROUTINE_PRIORITIES          ( 2 )

/* ---------- 钩子: 留空 ---------- */
#define configUSE_IDLE_HOOK                      0
#define configUSE_TICK_HOOK                      0
#define configUSE_DAEMON_TASK_STARTUP_HOOK       0
#define configCHECK_FOR_STACK_OVERFLOW           2   /* 方法2: 检查栈末标记, 溢出进 hook */
#define configUSE_MALLOC_FAILED_HOOK             1   /* 堆不够进 hook, 不静默失败 */

/* ---------- 运行时统计: 关, 避免必须配 TIM 输入捕获 ---------- */
#define configGENERATE_RUN_TIME_STATS            0

/* ---------- Tickless Idle: 关, SysTick 关掉后 HAL 调度会偏 ---------- */
#define configUSE_TICKLESS_IDLE                  0

/* ---------- 内存: heap_4 + 纯动态 ---------- */
#define configSUPPORT_STATIC_ALLOCATION          0
#define configSUPPORT_DYNAMIC_ALLOCATION         1
#define configAPPLICATION_PROVIDES_cOutputBuffer 0
/* 12KB -> 8KB：3 个任务(TCB+1KB 栈)约 3.4KB，两个队列约 0.3KB，
 * 留 4KB 余量。验证方法：断点看 xPortGetFreeHeapSize()，长期 > 1KB 即可再降。 */
#define configTOTAL_HEAP_SIZE                    ( ( size_t ) ( 8U * 1024U ) )
#define configAPPLICATION_ALLOCATED_HEAP         0

/* ---------- 中断优先级 ----------
 * STM32F1 是 Cortex-M3, 优先级寄存器 8 bit 但只实现高 4 bit
 *   -> configPRIO_BITS = 4
 * configKERNEL_INTERRUPT_PRIORITY: 最低, 给 SysTick/PendSV/SVC
 *   = 15 << (8-4) = 0xF0
 * configMAX_SYSCALL_INTERRUPT_PRIORITY:
 *   = 5 << (8-4) = 0x50
 * 数值 >= 0x50 (即逻辑优先级 5..15) 的中断 FreeRTOS 会保护起来, 可安全调 xxxFromISR。
 */
#define configPRIO_BITS                          4
#define configLIBRARY_LOWEST_INTERRUPT_PRIORITY  15
#define configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY  5
#define configKERNEL_INTERRUPT_PRIORITY          ( configLIBRARY_LOWEST_INTERRUPT_PRIORITY  << ( 8 - configPRIO_BITS ) )
#define configMAX_SYSCALL_INTERRUPT_PRIORITY     ( configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY << ( 8 - configPRIO_BITS ) )

/* ---------- 可选 API: 只留代码里真正调用到的（其余置 0 省 Flash） ----------
 * 用到的：vTaskDelay / xTaskGetTickCount(采样时间戳) /
 *         xTaskGetSchedulerState(bsp_uart_dma.c 判中断里能否发通知) /
 *         uxTaskGetStackHighWaterMark(调试时读栈余量)。
 * 任务通知 API 由 configUSE_TASK_NOTIFICATIONS 控制, 不在这里列。 */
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

/* ---------- Cortex-M 端口优化 (查表法 O(1) 就绪任务选择) ---------- */
#define configUSE_PORT_OPTIMISED_TASK_SELECTION  1

/* ---------- 断言: 触发就锁死, 方便定位 ---------- */
#ifndef configASSERT
    #define configASSERT( x )                                        \
        do {                                                          \
            if( ( x ) == 0 ) {                                        \
                taskDISABLE_INTERRUPTS();                             \
                for( ;; ) { }                                         \
            }                                                         \
        } while( 0 )
#endif

/* ---------- CMSIS 异常重映射 ----------
 * 把 FreeRTOS 移植层的 xPortPendSVHandler / vPortSVCHandler / xPortSysTickHandler
 * 重命名到 CMSIS 标准异常名。代价是 stm32f1xx_it.c 里同名的空函数必须删掉。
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
| `configKERNEL_INTERRUPT_PRIORITY` | `15 << (8-4) = 0xF0` | 内核SysTick/PendSV/SVC 用最低优先级，不阻塞外设中断 |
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
/* 必须删除，否则链接报 multiple definition：
 *   void SVC_Handler(void)      { }
 *   void PendSV_Handler(void)   { }
 *   void SysTick_Handler(void)  { }
 * FreeRTOSConfig.h 末尾的三条宏已经把 port.c 里的
 * vPortSVCHandler / xPortPendSVHandler / xPortSysTickHandler
 * 重命名为这三个名字。 */
```

删完后确认这个文件里还有 `EXTI0_IRQHandler` / `EXTI3_IRQHandler` / `EXTI4_IRQHandler` / `TIM1_UP_IRQHandler`，并且分别调用 `HAL_GPIO_EXTI_IRQHandler(...)` / `HAL_TIM_IRQHandler(&htim1)`。**只有那三个系统异常 handler 归 FreeRTOS，外设中断仍由 `it.c` 管。**

> ⚠️ CubeMX 每次重新 GENERATE CODE 会把这三个空函数加回来。重生成后要再删一次，这是本工程 recurring 的坑。

## S2.5 CMakeLists.txt 追加（工程名 `Source_Study`）

S1 的 `CMakeLists.txt` 里有一行占位注释：

```cmake
# 【以后每阶段在这里追加 target_sources(...)，S1 暂时没有手写模块】
```

把它替换成下面这段（**精确追加**，路径大小写按实际目录）：

```cmake
# FreeRTOS kernel —— 放在 Third_Party/ 下, CubeMX 重新生成不会清空
# (Middlewares/ 在每次 Generate 时会被整个删掉, 不要再放用户自管源码)
target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    Third_Party/FreeRTOS/tasks.c
    Third_Party/FreeRTOS/queue.c
    Third_Party/FreeRTOS/list.c
    # 裁剪：软件定时器/事件组/流缓冲/协程本项目都没用到，不参与编译省 Flash。
    # 若以后要用，把对应宏在 FreeRTOSConfig.h 里打开并取消下面的注释。
    # Third_Party/FreeRTOS/timers.c
    # Third_Party/FreeRTOS/event_groups.c
    # Third_Party/FreeRTOS/stream_buffer.c
    # Third_Party/FreeRTOS/croutine.c
    # 内存管理：heap_4.c 带碎片合并，最常用
    Third_Party/FreeRTOS/portable/MemMang/heap_4.c
    # 移植层：GCC + Cortex-M3（不要改用 portable/RVDS，那是 ARMCC/Keil 的汇编语法）
    Third_Party/FreeRTOS/portable/GCC/ARM_CM3/port.c
)
```

再在 `target_include_directories` 里追加这三行（前两行是内核头与移植头，第三行是让 `#include "FreeRTOSConfig.h"` 能找到配置文件）：

```cmake
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
    Third_Party/FreeRTOS/include                  # FreeRTOS.h / task.h / queue.h ...
    Third_Party/FreeRTOS/portable/GCC/ARM_CM3     # portmacro.h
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
        "${workspaceFolder}/Third_Party/FreeRTOS/portable/GCC/ARM_CM3",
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
 * S2: 引入 FreeRTOS（原生内核，不是 CubeMX Middlewares 版本）。
 * 两个头文件顺序固定：先 FreeRTOS.h，再 task.h。
 * ------------------------------------------------------------------------ */
#include "FreeRTOS.h"
#include "task.h"

/* 私有函数原型 */
void SystemClock_Config(void);
static void MX_GPIO_Init(void);

static void Dht11Task( void *argument );   /* 1000ms 翻转 LED0 */
static void LcdTask(   void *argument );   /*  500ms 翻转 LED1 */
static void UartTask(  void *argument );   /* 2000ms 翻转背光 + 打印占位 */

/* 任务栈深度：单位是"字"(word)，不是字节。256 * 4 = 1KB。
 * 以后 LcdTask 里要调用 snprintf，栈吃得更多，所以统一给 256 字。 */
#define TASK_STACK_DEPTH        256U

/* 优先级：数值越大优先级越高，合法范围 0~4（见 configMAX_PRIORITIES=5）。
 * 0 留给空闲任务；UartTask 最高保证命令响应快。 */
#define DHT11_TASK_PRIO         3U
#define UART_TASK_PRIO          4U
#define LCD_TASK_PRIO           2U

/* --------------------------------------------------------------------------
 * main：初始化硬件 -> 创建三个任务 -> 启动调度器。
 * 注意：vTaskStartScheduler() 正常情况永不返回；一旦返回说明堆不够或者
 * 调度器启动失败，落到下面的 Error_Handler()。
 *
 * HAL 的 1ms 时基仍然来自 TIM1（S1 选的 Timebase Source），
 * SysTick 已经交给 FreeRTOS 做系统节拍，两边不冲突。
 * ------------------------------------------------------------------------ */
int main(void)
{
  /* 复位外设、初始化 Flash 接口与 HAL 库（内部 HAL_InitTick -> TIM1） */
  HAL_Init();

  /* 系统时钟：HSE 8MHz -> PLL x9 -> 72MHz */
  SystemClock_Config();

  /* GPIO（LED / 按键 EXTI / 背光 / DHT11 数据脚） */
  MX_GPIO_Init();

  /* 精英板 LED：高电平点亮，所以 RESET 是灭 */
  HAL_GPIO_WritePin(LED0_GPIO_Port, LED0_Pin, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(LED1_GPIO_Port, LED1_Pin, GPIO_PIN_RESET);

  /* LCD 背光先不亮；这里后面只当"第三个任务指示灯"用 */
  HAL_GPIO_WritePin(LCD_BL_GPIO_Port, LCD_BL_Pin, GPIO_PIN_RESET);

  /* DHT11 数据脚空闲保持高；S4 会改成输入/开漏切换读时序 */
  HAL_GPIO_WritePin(DHT11_DATA_GPIO_Port, DHT11_DATA_Pin, GPIO_PIN_SET);

  /* 调度器启动前创建任务：这些 API 此时用的是 heap_4，
   * configTOTAL_HEAP_SIZE = 8KB，三个 256 字栈的任务放得下。 */
  xTaskCreate( Dht11Task, "dht11", TASK_STACK_DEPTH, NULL, DHT11_TASK_PRIO, NULL );
  xTaskCreate( LcdTask,   "lcd",   TASK_STACK_DEPTH, NULL, LCD_TASK_PRIO,   NULL );
  xTaskCreate( UartTask,  "uart",  TASK_STACK_DEPTH, NULL, UART_TASK_PRIO,  NULL );

  /* 启动调度器：从此 main() 不再往下走，CPU 交给三个任务轮流用 */
  vTaskStartScheduler();

  /* 只有堆分配失败 / 调度器启动失败才会到这里 */
  Error_Handler();
}

/* --------------------------------------------------------------------------
 * Dht11Task：本阶段先只翻转 LED0，周期 1000ms。
 * vTaskDelay 是"相对延时"，让任务进入阻塞态，不占用 CPU。
 * ------------------------------------------------------------------------ */
static void Dht11Task( void *argument )
{
  ( void ) argument;

  for (;;)
  {
    HAL_GPIO_TogglePin(LED0_GPIO_Port, LED0_Pin);
    vTaskDelay( pdMS_TO_TICKS( 1000U ) );
  }
}

/* --------------------------------------------------------------------------
 * LcdTask：本阶段先只翻转 LED1，周期 500ms（比 LED0 快一倍）。
 * 这就是"并发"最直观的证据：两个不同频率的波形互不干扰。
 * ------------------------------------------------------------------------ */
static void LcdTask( void *argument )
{
  ( void ) argument;

  for (;;)
  {
    HAL_GPIO_TogglePin(LED1_GPIO_Port, LED1_Pin);
    vTaskDelay( pdMS_TO_TICKS( 500U ) );
  }
}

/* --------------------------------------------------------------------------
 * UartTask：本阶段翻转背光，周期 2000ms。
 * 串口打印先留占位：S6 接好 USART1 + DMA 并 retarget _write 之后，
 * 把下面注释里的 printf 打开即可看到三个任务各自的节拍。
 * ------------------------------------------------------------------------ */
static void UartTask( void *argument )
{
  uint32_t loopCnt = 0U;

  ( void ) argument;

  for (;;)
  {
    loopCnt++;

    /* 串口打印占位（需要 _write 重定向或 BSP_UART_Send 后才能开）：
     * printf( "[uart] loop=%lu tick=%lu\r\n", loopCnt, xTaskGetTickCount() ); */
    ( void ) loopCnt;

    HAL_GPIO_TogglePin(LCD_BL_GPIO_Port, LCD_BL_Pin);
    vTaskDelay( pdMS_TO_TICKS( 2000U ) );
  }
}

/* --------------------------------------------------------------------------
 * SystemClock_Config：与原工程 main.c 完全一致。
 * SYSCLK=72MHz, HCLK=72MHz, PCLK1=36MHz(APB1), PCLK2=72MHz(APB2)。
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
 * MX_GPIO_Init：沿用 S1，最后把三个 EXTI 的抢占优先级设为 6。
 * 6 >= configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY(5)，
 * 以后在这些中断里调 xQueueSendFromISR 之类是安全的。
 * ------------------------------------------------------------------------ */
static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};

  __HAL_RCC_GPIOE_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();
  __HAL_RCC_GPIOG_CLK_ENABLE();

  /* 输出初值：LED 灭、背光灭、DHT11 数据线空闲高 */
  HAL_GPIO_WritePin(LED1_GPIO_Port, LED1_Pin, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(LCD_BL_GPIO_Port, LCD_BL_Pin, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(LED0_GPIO_Port, LED0_Pin, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(DHT11_DATA_GPIO_Port, DHT11_DATA_Pin, GPIO_PIN_SET);

  /* PE3 / PE4：按键按下接地 -> 下降沿，内部上拉 */
  GPIO_InitStruct.Pin  = KEY1_Pin | KEY0_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_IT_FALLING;
  GPIO_InitStruct.Pull = GPIO_PULLUP;
  HAL_GPIO_Init(GPIOE, &GPIO_InitStruct);

  /* PE5：LED1 推挽输出 */
  GPIO_InitStruct.Pin   = LED1_Pin;
  GPIO_InitStruct.Mode  = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull  = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(LED1_GPIO_Port, &GPIO_InitStruct);

  /* PA0：KEY_UP 按下接 3.3V -> 上升沿，内部下拉 */
  GPIO_InitStruct.Pin  = KEY_UP_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_IT_RISING;
  GPIO_InitStruct.Pull = GPIO_PULLDOWN;
  HAL_GPIO_Init(KEY_UP_GPIO_Port, &GPIO_InitStruct);

  /* PB0 背光 + PB5 LED0：推挽输出 */
  GPIO_InitStruct.Pin   = LCD_BL_Pin | LED0_Pin;
  GPIO_InitStruct.Mode  = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull  = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /* PG9：DHT11 数据脚，当前先当普通输出用 */
  GPIO_InitStruct.Pin   = DHT11_DATA_Pin;
  GPIO_InitStruct.Mode  = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull  = GPIO_PULLUP;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(DHT11_DATA_GPIO_Port, &GPIO_InitStruct);

  /* 三个 EXTI：优先级 6（给 FreeRTOS 留安全余量），并使能 */
  HAL_NVIC_SetPriority(EXTI0_IRQn, 6, 0);
  HAL_NVIC_EnableIRQ(EXTI0_IRQn);
  HAL_NVIC_SetPriority(EXTI3_IRQn, 6, 0);
  HAL_NVIC_EnableIRQ(EXTI3_IRQn);
  HAL_NVIC_SetPriority(EXTI4_IRQn, 6, 0);
  HAL_NVIC_EnableIRQ(EXTI4_IRQn);
}

/* --------------------------------------------------------------------------
 * EXTI 回调：沿用 S1，按键只翻转 LED，不调任何 FreeRTOS API，
 * 所以即使优先级 6 也只是"合规"，不会触发 configASSERT。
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
 * TIM1 时基的周期回调：HAL 用 TIM1 代替 SysTick 产生 1ms 滴答。
 * SysTick 已被 FreeRTOS 占用，这个函数必须保留在 main.c。
 * ------------------------------------------------------------------------ */
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
  if (htim->Instance == TIM1)
  {
    HAL_IncTick();
  }
}

/* 错误处理：先关全局中断，死循环。 */
void Error_Handler(void)
{
  __disable_irq();
  while (1)
  {
  }
}
```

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
- [ ] 调试器里暂停，调用栈能看到 `Dht11Task` / `LcdTask` / `UartTask` 三个任务，其中一个在 `vTaskDelay` 里阻塞。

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
5. **堆是"隐形内存"**：`xTaskCreate` 从 8KB 堆里切 TCB + 栈；堆不够不会编译报错，只会在运行时静默失败。

**完成判定**：S2.8 全部打勾 → 回复"下一步"，我展开 **S3：LCD 驱动（FSMC + 字库 + 界面框架）**。

**下一步预告**：S11 会回到 `FreeRTOSConfig.h`，把这一阶段留下的裁剪项（定时器/事件组/互斥量/`INCLUDE_*`）逐条算给你看，并用 `arm-none-eabi-size` 拿出真实体积对比。
