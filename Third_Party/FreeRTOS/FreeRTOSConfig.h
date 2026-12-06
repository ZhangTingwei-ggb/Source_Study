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