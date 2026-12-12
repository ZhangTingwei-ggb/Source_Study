# S11：用证据配置 FreeRTOS 资源

> 前置：三个任务稳定运行。目标：理解当前配置、测量堆和栈余量，并保留可定位的失败处理。

## 1. 当前工程已经采用精简配置

完整配置在 [FreeRTOSConfig.h](../Third_Party/FreeRTOS/FreeRTOSConfig.h)，S2 已解释主要宏。本章不用先把系统故意改成“全开”，也不声称某些数字是通用默认值。

| 当前值 | 含义 | 调整前要确认 |
|---|---|---|
| `configMAX_PRIORITIES=5` | 合法任务优先级 0～4 | 最高任务优先级是否仍为 4 |
| `configTOTAL_HEAP_SIZE=8192` | heap_4 管理的动态内存 | 包含任务栈、TCB、队列、空闲任务等 |
| `configUSE_TIMERS=0` | 没有软件定时器任务 | 代码是否使用 `xTimer*` |
| mutex/semaphore/queue sets 为 0 | 当前不需要这些对象 | 增加共享外设访问时是否需要重新启用 |
| `configUSE_TASK_NOTIFICATIONS=1` | UART ISR 唤醒任务 | 通知 API 不靠 `INCLUDE_*` 开关控制 |
| `configCHECK_FOR_STACK_OVERFLOW=2` | 执行栈指针边界及标记检查 | 能检测一部分越界，不能保证所有内存破坏都先进入钩子 |
| `configUSE_MALLOC_FAILED_HOOK=1` | 分配失败进入应用钩子 | 同时检查对象创建返回值 |

部分 `INCLUDE_*` 是实际可选 API 开关，部分函数在当前内核并不由同名自定义宏裁剪。以 FreeRTOS V11.1.0 源码中的 `#if` 和链接结果为准，不把“只剩四个 1”当作优化成果。

## 2. 栈与堆不是同一个数字

任务创建的栈深度 256 以 `StackType_t` 为单位，本机 4 字节一字，即 1024 字节。任务栈也来自 heap_4，但运行中的栈使用量和堆剩余量分别测量：

```c
size_t free_heap_bytes = xPortGetFreeHeapSize();
size_t minimum_heap_bytes = xPortGetMinimumEverFreeHeapSize();
UBaseType_t unused_stack_words = uxTaskGetStackHighWaterMark(NULL);
(void)free_heap_bytes;
(void)minimum_heap_bytes;
(void)unused_stack_words;
```

将观察片段放在任务的稳定路径，避免反复调试器求值调用改变时序。栈高水位返回字数，不是字节；最低堆余量反映运行至今的最坏点，不等于未来永不失败。

`snprintf()`、协议局部数组和深层调用可能增加栈需求。先在最重负载下测量，再调整某个具体任务的栈；不要因为 HardFault 就盲目把所有栈翻倍。

## 3. 失败钩子保持一份

`main.c` 已有以下钩子，不要重复定义。当前 `Error_Handler()` 关中断、点亮两灯、停住，调试器可从调用栈判断来源。

```c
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

方法 1 侧重保存的栈指针边界，方法 2 还检查初始化标记。越界写可能先破坏返回地址、对象或其他内存，钩子不是内存保护单元，也不保证每次都比 HardFault 更早触发。

## 4. 构建与测量

本工程内核最小文件为 `tasks.c`、`queue.c`、`list.c`、`portable/ARM_CM3/port.c`、`portable/ARM_CM3/MemMang/heap_4.c`。没有使用的 timer/event/stream/co-routine 模块不加入源文件列表。

链接器启用了函数/数据分段及 `--gc-sections`；即使某模块被编译，也不代表它的全部代码都留在最终 ELF。宏、编译输入、链接保留量是三个不同层面。

```powershell
cmake --build --preset Debug
arm-none-eabi-size build/Debug/Source_Study.elf
```

| 配置版本 | text | data | bss | 最低堆余量 | 各任务最低未用栈字数 |
|---|---|---|---|---|---|
| 修改前 | ____ | ____ | ____ | ____ | ____ |
| 修改后 | ____ | ____ | ____ | ____ | ____ |

每次只改一项，并在同一功能负载下对比。不为了制造“节省数值”而恢复无用功能；没有可靠基线就只报告当前资源占用。

- [ ] 正常负载和串口请求压力下，三个任务、队列均正常。
- [ ] 记录最低堆和各任务栈余量，单位明确。
- [ ] 所有对象创建都检查返回值，钩子只有一份。
- [ ] 宏删除后没有调用缺失；中断优先级和异常向量保持正确。
- [ ] 记录当前 RWX 链接段警告与代码错误的区别，不把隐藏警告当优化。

完成后进入 [S12](LEARN_S12_IAP.md)，先检查 Flash 分区与启动流程，再进行升级实验。
