# S11　FreeRTOS 裁剪：把用不上的内核功能全部关掉

> **本阶段依赖上一阶段已完成**：必须先完成 S2（FreeRTOS 骨架：三任务并发 + heap_4 + 中断优先级验证），也就是说 `Third_Party/FreeRTOS/` 已经放好、`FreeRTOSConfig.h` 已整份敲过、`CMakeLists.txt` 已能编出 `.elf`、三个不同频率的 LED/背光已经正常闪。如果 S2 还没跑通，先回去打勾验证清单——裁剪是在"能动"的基础上省体积，不是在"不动"的板上瞎改配置。

## S11.0 这一关的目标

把"默认全开"的 FreeRTOS 配置，收缩成**只覆盖本工程真正用到的 API**的版本，让 Flash / RAM 都降下来，并且给内存故障装两个"黑盒子"钩子：

1. 关掉软件定时器、事件组、流缓冲、协程、互斥量、计数信号量、队列集；
2. 把 `INCLUDE_*` 从"全开"砍到只剩 4 个；
3. `configMAX_PRIORITIES` 7 → 5，堆 12KB → 8KB；
4. 打开栈溢出检查（方法 2）与堆分配失败钩子，出问题时双 LED 点亮停机；
5. 用 `arm-none-eabi-size` 量出裁剪前后的真实数字。

> 说明：原工程 `Source/Third_Party/FreeRTOS/FreeRTOSConfig.h` **已经是裁剪后的最终值**。所以本阶段的任务不是"照抄一个新文件"，而是：拿这份配置当答案，逐项理解每个 1 和 0 的背后代价，并在你自己的 `Source_Study` 里**核对/改成这些值**。

## S11.1 裁剪表（原值 → 改后 → 理由）

| 项 | 原值（CubeMX/官方模板默认） | 改后（本工程实际值） | 理由 |
|---|---|---|---|
| `configUSE_TIMERS` | `1` | `0` | 没用软件定时器，`timers.c` 不编译，连带 `xTimer*` API 全部不生成代码 |
| event group / stream buffer | 参与编译 | 不参与编译 | 本工程没用到，对应 `event_groups.c` / `stream_buffer.c` 从 `target_sources` 注释掉 |
| `configUSE_MUTEXES` | `1` | `0` | LCD 只有 `LcdTask` 一个使用者，串口只有 `UartTask` 一个发送者，无并发写 |
| `configUSE_RECURSIVE_MUTEXES` | `1` | `0` | 同上，递归锁用不上 |
| `configUSE_COUNTING_SEMAPHORES` | `1` | `0` | 用任务通知（`configUSE_TASK_NOTIFICATIONS=1`）代替，更轻 |
| `configUSE_QUEUE_SETS` | `1` | `0` | 没有"同时等多队列"的需求 |
| `configUSE_CO_ROUTINES` | `1` | `0` | 不用协程，`croutine.c` 不编译 |
| `configMAX_PRIORITIES` | `7` | `5` | 实际只用 0（空闲）/ 2（LCD）/ 3（DHT11）/ 4（UART），就绪表按优先级数量占 RAM |
| `INCLUDE_*`（约 22 个） | 全开 | 只留 4 个 | 只留 `vTaskDelay`、`xTaskGetTickCount`、`xTaskGetSchedulerState`、`uxTaskGetStackHighWaterMark`；其余 API 不生成代码 |
| `configTOTAL_HEAP_SIZE` | `12KB` | `8KB` | 实测 3 任务（TCB + 1KB 栈）约 3.4KB + 2 队列约 0.3KB，8KB 留约 4KB 余量 |
| `configCHECK_FOR_STACK_OVERFLOW` | `0` | `2` | 栈溢出不再悄悄破坏内存，而是进钩子点灯停机（方法 2：栈末标记） |
| `configUSE_MALLOC_FAILED_HOOK` | `0` | `1` | 堆分配失败不再静默返回 NULL，进钩子点灯停机 |
| `configTICK_TYPE_WIDTH_IN_BITS` | 未定义 / 与旧宏共存 | `TICK_TYPE_WIDTH_32_BITS` | V11.1.0 互斥宏，**不能**再定义 `configUSE_16_BIT_TICKS` |
| `configUSE_TICKLESS_IDLE` | `1` | `0` | 关掉 SysTick 后 HAL 时基会偏；本工程不做 tickless 低功耗调度 |
| `configGENERATE_RUN_TIME_STATS` | `1` | `0` | 运行统计必须额外配一个 TIM 输入捕获，没必要 |
| 静态分配 | `1` | `0` | 全动态分配，省掉 `vApplicationGetIdleTaskMemory` 等回调 |

### 逐项怎么改

**1）`FreeRTOSConfig.h` 的关键差异**（完整文件见 S2.3；这里只列本阶段关心的"改动后的样子"）：

```c
/* 系统裁掉的功能：全部置 0 */
#define configUSE_MUTEXES                        0
#define configUSE_RECURSIVE_MUTEXES              0
#define configUSE_COUNTING_SEMAPHORES            0
#define configUSE_QUEUE_SETS                     0
#define configUSE_TIMERS                         0
#define configUSE_CO_ROUTINES                    0
#define configMAX_CO_ROUTINE_PRIORITIES          ( 2 )

/* 优先级与堆：从 7 / 12KB 收到 5 / 8KB */
#define configMAX_PRIORITIES                     ( 5 )   /* 实际只用 0(idle)/2/3/4 */
#define configTOTAL_HEAP_SIZE                    ( ( size_t ) ( 8U * 1024U ) )

/* V11.1.0：只留新宏，不能与旧宏共存 */
#define configTICK_TYPE_WIDTH_IN_BITS            ( TICK_TYPE_WIDTH_32_BITS )
/* #define configUSE_16_BIT_TICKS  ← 这一行必须不存在 */

/* 内存故障钩子：打开 */
#define configCHECK_FOR_STACK_OVERFLOW           2   /* 方法2: 检查栈末标记, 溢出进 hook */
#define configUSE_MALLOC_FAILED_HOOK             1   /* 堆不够进 hook, 不静默失败 */

/* 可选 API：只留代码真正调到的 4 个，其余全部改 0 */
#define INCLUDE_vTaskPrioritySet                 0
#define INCLUDE_uxTaskPriorityGet                0
#define INCLUDE_vTaskDelete                      0
#define INCLUDE_vTaskSuspend                     0
#define INCLUDE_vTaskDelayUntil                  0
#define INCLUDE_vTaskDelay                       1   /* 三个任务都用它 */
#define INCLUDE_xTaskGetSchedulerState           1   /* 中断里判断调度器状态 */
#define INCLUDE_xTaskGetCurrentTaskHandle        0
#define INCLUDE_uxTaskGetStackHighWaterMark      1   /* 读栈余量，调 TASK_STACK_DEPTH */
#define INCLUDE_xTaskGetIdleTaskHandle           0
#define INCLUDE_eTaskGetState                    0
#define INCLUDE_xTimerPendFunctionCall           0
#define INCLUDE_xTaskAbortDelay                  0
#define INCLUDE_xTaskGetHandle                   0
#define INCLUDE_xQueueGetMutexHolder             0
#define INCLUDE_xSemaphoreGetMutexHolder         0
#define INCLUDE_xTaskGetApplicationTaskTag       0
#define INCLUDE_xTaskResumeFromISR               0
#define INCLUDE_xTaskGetTickCount                1   /* 采样时间戳/打印 */
#define INCLUDE_xTaskGetTickCountFromISR         0
#define INCLUDE_xTaskCatchUpTicks                0
#define INCLUDE_xTaskResume                      0

/* 关掉 timer 的连带参数：随 configUSE_TIMERS=0 一起失效，留着也不生成代码 */
/* #define configTIMER_TASK_PRIORITY  ... */
/* #define configTIMER_QUEUE_LENGTH   ... */
/* #define configTIMER_TASK_STACK_DEPTH ... */

/* 任务通知不受 INCLUDE_* 控制，由这个总开关控制 */
#define configUSE_TASK_NOTIFICATIONS             1
```

> 改动原则：**`INCLUDE_*` 置 0 只是"不编译该 API 的函数体"，但只要你代码里调用了它，就会链接报 `undefined reference`**。所以每关掉一个，先 `grep` 一遍自己的 `Core/` 目录确认没人用。

**2）`CMakeLists.txt` 的对应改动**：光改宏还不够——`timers.c` / `event_groups.c` / `stream_buffer.c` / `croutine.c` 这些文件即使源码里被 `#if` 包住，加进 `target_sources` 仍会进入编译单元（至少多一次预处理）。把它们注释掉：

```cmake
target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    # 必须保留的最小集合
    Third_Party/FreeRTOS/tasks.c
    Third_Party/FreeRTOS/queue.c
    Third_Party/FreeRTOS/list.c
    Third_Party/FreeRTOS/portable/MemMang/heap_4.c
    Third_Party/FreeRTOS/portable/GCC/ARM_CM3/port.c

    # 裁剪：软件定时器/事件组/流缓冲/协程本项目都没用到，不参与编译省 Flash。
    # 若以后要用，把对应宏在 FreeRTOSConfig.h 里打开并取消下面的注释。
    # Third_Party/FreeRTOS/timers.c
    # Third_Party/FreeRTOS/event_groups.c
    # Third_Party/FreeRTOS/stream_buffer.c
    # Third_Party/FreeRTOS/croutine.c
)

target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
    Third_Party/FreeRTOS/include                  # FreeRTOS.h / task.h / queue.h ...
    Third_Party/FreeRTOS/portable/GCC/ARM_CM3     # portmacro.h
    Third_Party/FreeRTOS                          # FreeRTOSConfig.h
)
```

> 注意：`configUSE_TIMERS=0` 时不要同时把 `timers.c` 加回来——虽然一般也能编过，但会在固件里留下永远跑不到的函数，违背裁剪初衷。

## S11.2 两个安全钩子（完整可敲）

打开这两个宏之后，FreeRTOS 内核会在特定时刻调用**由你实现**的函数。原工程 `Source/Core/Src/main.c` 的实现如下，照敲到 `Source_Study/Core/Src/main.c` 里：

```c
/* FreeRTOS 裁剪后的两个安全钩子：栈溢出 / 堆分配失败时点亮双 LED 并停机，
 * 便于在调试器里一眼看出是内存问题而不是任务逻辑问题。 */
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
```

### 放在哪里

放进 `main.c` 的 `/* USER CODE BEGIN 4 */` 与 `/* USER CODE END 4 */` 之间：

```c
/* USER CODE BEGIN 4 */
/* 把上面两个钩子函数粘在这里 */
/* USER CODE END 4 */
```

- 这个区域是 CubeMX 承诺保留的"用户区"，重新 GENERATE CODE 不会被冲掉。
- 原工程实际把这两个函数放在 `HAL_TIM_PeriodElapsedCallback` 之后（同属 `main.c` 的用户代码段），效果完全一样；你照 S2.6 那份 `main.c` 的结构，放在 TIM1 回调下面也行。
- 前置条件：`main.c` 顶部已 `#include "FreeRTOS.h"` 和 `#include "task.h"`（S2.6 已做）；`LED0_Pin` / `LED1_Pin` 由 S1 的 `main.h` 定义，且**高电平点亮**。
- 两个钩子都先 `__disable_irq()` 再点灯再 `for(;;)`：不让任何中断再来搅局，调试器一暂停就能看到停在这里。

### 为什么栈溢出检查用"方法 2"

`configCHECK_FOR_STACK_OVERFLOW = 2` 的含义：

- **方法 1**（值 1）：只检查任务栈顶的若干固定字节是否被改写。栈用得少、溢出刚好越过检查区时会漏检——而我们的任务只有 256 字（1KB）栈，本身体积小、写穿风险高，漏检代价大。
- **方法 2**（值 2）：任务创建时在全 RAM 栈底写一组标记魔数（`0xA5A5A5A5`），每次切换时检查栈末若干字是否还是这个魔数。只要栈从底部往上写穿，必被抓住——适合"栈不大 + 有 `snprintf` 这类深调用"的场景（后面 `LcdTask` 会用到）。
- 代价：每次上下文切换多读几个字；对 72MHz 的 F103 可以忽略。
- 触发后内核调用 `vApplicationStackOverflowHook()`，我们用**双 LED 常亮**停机：不是"逻辑卡死"，而是"内存出事"的专属信号。同理 `configUSE_MALLOC_FAILED_HOOK = 1` 让 `pvPortMalloc()` 失败时也进钩子，不会出现"任务没创建但程序照跑"的诡异现象。

## S11.3 `arm-none-eabi-size` 对比（自己填）

裁剪前后各跑一次，把真实数字填进表里。命令：

```powershell
cd D:\STM32CubeMX-6.11.1-Win\project\Source_Study
cmake --build --preset Debug
arm-none-eabi-size build\Debug\Source_Study.elf
```

| 版本 | text | data | bss | 说明 |
|---|---|---|---|---|
| 裁剪前 | ____ | ____ | ____ | 保持 S2 的完整配置，先 `size` 一次并记下 |
| 裁剪后 | ____ | ____ | ____ | 本次提交（关 timers/event/stream/croutine、削 `INCLUDE_*`、堆 8KB） |

怎么看：

- `text` 下降 = 不用的内核代码没进 Flash（主要是 `timers.c` / `event_groups.c` / `stream_buffer.c` / `croutine.c` 和一批 `INCLUDE_*` API）。
- `bss` 变化 = 堆（8KB 的 `ucHeap`）+ 空闲任务栈 + 内核全局变量；堆从 12KB 降到 8KB，理论上 `bss` 少 4KB，但如果 `configMAX_PRIORITIES` 等也有变化，以实测为准。
- `data` 一般不变（本工程没有大块已初始化全局量）。

> 简历/实验报告里写"FreeRTOS 裁剪后 Flash 减少 ___ KB、RAM 减少 ___ KB"，就把这两行的差值填进去，别写估算值。

## S11.4 验证清单（全部打勾才算裁剪成功）

- [ ] 编译零错误、零警告；裁剪后三个任务的 LED/背光闪烁频率和 S2 完全一致（裁剪不能改变功能）。
- [ ] 按键仍可用（EXTI 优先级仍为 6，回调里没调 `xxxFromISR` 也没触发 `configASSERT`）。
- [ ] `configUSE_TIMERS=0`，`CMakeLists.txt` 里 `timers.c` / `event_groups.c` / `stream_buffer.c` / `croutine.c` 四行已注释。
- [ ] `INCLUDE_*` 只剩 4 个 1：`vTaskDelay`、`xTaskGetTickCount`、`xTaskGetSchedulerState`、`uxTaskGetStackHighWaterMark`；编译器没有 `undefined reference`。
- [ ] `configMAX_PRIORITIES=5`；三个任务优先级分别是 2/3/4，没有 5 及以上（越界会触发 `configASSERT`）。
- [ ] `configTOTAL_HEAP_SIZE=8KB`；`xPortGetFreeHeapSize()` 长期 > 1KB（在调试器里加断点/ watch 看返回值）。
- [ ] 把某个任务的栈临时改成 32 字、在函数里开个大局部数组故意写穿，能触发 `vApplicationStackOverflowHook`，双 LED 常亮停机；调回 `TASK_STACK_DEPTH` 后恢复正常。
- [ ] 临时把堆改成 1KB 让 `xTaskCreate` 失败，能触发 `vApplicationMallocFailedHook`，双 LED 常亮停机；改回 8KB 后恢复。
- [ ] `arm-none-eabi-size` 表格已填好真实数字，裁剪后 `text` 和 `bss` 都比裁剪前小。

## S11.5 常见坑（先看这里，再翻原工程）

| 现象 | 原因 / 处理 |
|---|---|
| 裁剪后编译报 `undefined reference to vTaskDelete / xTimerCreate ...` | 对应 `INCLUDE_*` 被置 0 但代码里还在调用；要么恢复该宏为 1，要么删掉调用。`configUSE_TIMERS=0` 时所有 `xTimer*` 都不可用 |
| 栈溢出钩子一直误触发 | 任务栈太小（例如为了省 RAM 改成 64 字），或任务里用了大局部数组 / `snprintf`；把 `TASK_STACK_DEPTH` 调回 256 字，或把大数组改 `static` |
| 堆分配失败钩子一上电就亮双灯 | `configTOTAL_HEAP_SIZE=8KB` 但实际创建的任务/队列更多，或者有人开了大队列；先临时改回 12KB 验证，再按 `xPortGetFreeHeapSize()` 余量压到刚好 |
| 栈溢出钩子永远不触发（故意写穿也没反应） | `configCHECK_FOR_STACK_OVERFLOW` 不是 2，或者 `stm32f1xx_it.c` 里 SysTick 被自己重定义导致内核 tick 没跑；检查 S2.4 的删除动作 |
| 链接报 `multiple definition of SVC_Handler / PendSV_Handler / SysTick_Handler` | 和 S2 一样的坑：CubeMX 重生成把三个空 handler 加回 `stm32f1xx_it.c`；再删一次 |
| 编译报 `configTICK_TYPE_WIDTH_IN_BITS` 相关冲突 | 自己又加了 `configUSE_16_BIT_TICKS`；V11.1.0 只留 `TICK_TYPE_WIDTH_32_BITS` |
| `configMAX_PRIORITIES` 写成 4 结果任务调度异常 | 合法值必须 **大于** 你用到的最大优先级；UartTask 是 4，所以至少 5（即 0~4 五级） |
| EXTI 里想发通知却死机 | 优先级数值必须 ≥5；S1 已设 6，别在 CubeMX 重生成后变回 0 |
| `text` 几乎没降 | 只改了宏没改 `CMakeLists.txt`，四个 `.c` 仍在 `target_sources` 里；按 S11.1 第 2 步注释掉 |
| 堆从 12KB 改 8KB 后偶发重启 | heap_4 碎片合并需要余量；`xPortGetFreeHeapSize()` 长期低于 1KB 就不要再压，回到 12KB |
| 钩子点灯但灯不亮 | 你的板子 LED 极性可能与精英板 V2 相反（本工程约定 `SET` = 亮）；按 S1.7 的坑处理表对调 `SET`/`RESET` |

## S11.6 这一关你真正学到的东西

1. **裁剪不是改数字，是算账**：每个 `INCLUDE_*` 对应一段函数体，每个 `configUSE_*` 对应一个源文件的编译，堆大小对应 `bss` 里的 `ucHeap[]`。
2. **两个维度要同时动**：`FreeRTOSConfig.h` 的宏 + `CMakeLists.txt` 的 `target_sources`，少改一边都拿不到完整收益。
3. **内存故障要可见**：栈溢出（方法 2）和堆失败都必须落到双 LED 常亮的停机态，而不是留给 HardFault。
4. **用数据说话**：`arm-none-eabi-size` 的前后差值是裁剪效果的唯一证据。

**完成判定**：S11.4 全部打勾、`arm-none-eabi-size` 表格填上真实数字 → 回复"下一步"，我展开 **S3：LCD 驱动（FSMC + 字库 + 界面框架）**。

**下一步预告**：S3 会把 PB0 背光、FSMC 总线和 240×320 屏真正用起来，`LcdTask` 从"闪灯占位"升级成"阻塞等队列、刷新界面"，届时 `TASK_STACK_DEPTH` 和 `INCLUDE_*` 的余量会第一次被真正考验。
