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
