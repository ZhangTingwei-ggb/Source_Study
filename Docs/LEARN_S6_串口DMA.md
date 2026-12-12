# S6：USART1、DMA 和环形缓冲

> 前置：S5 显示和队列已跑通。目标：把 PC 发来的字节原样回显，理解硬件接收、中断搬运和任务处理的分工。

## 1. 一条字节流经过哪些地方

```mermaid
flowchart LR
    PC[PC / CH340] --> RX[PA10 / USART1]
    RX --> DMA[DMA1 Channel5: 256 bytes]
    DMA --> IRQ[HT / TC / IDLE interrupt]
    IRQ --> R[Ring: 512 slots, 511 usable]
    IRQ -->|notification| T[App_UartTask]
    R --> T
    T --> TX[HAL_UART_Transmit / PA9]
```

DMA 负责从串口数据寄存器搬字节。中断把 DMA 缓冲中新到的部分复制到软件环形缓冲，并通知任务；任务读取字节、处理内容、发送响应。中断里不打印、不做协议解析。

## 2. 硬件与 CubeMX

板载 CH340 的 TX 应连 MCU PA10（RX），RX 应连 PA9（TX）；按实际板图确认连接或跳线。串口参数先用 115200、8 数据位、无校验、1 停止位，关闭串口助手的自动换行。

本教程仍由 BSP 初始化 USART1/DMA，`.ioc` 继续保留 S3 的 GPIO/FSMC/TIM1 配置。不要同时生成另一份 UART MSP 初始化。无需仅为本阶段重新生成整个工程；若重新生成，要核对 FreeRTOS 的三个系统异常没有被空函数替代。

## 3. 完整文件

| 完整示例 | 手写到工程 |
|---|---|
| [ring_buffer.h](../Lessons/S6/ring_buffer.h)、[ring_buffer.c](../Lessons/S6/ring_buffer.c) | `Core/BSP/` |
| [bsp_uart_dma.h](../Lessons/S6/bsp_uart_dma.h)、[bsp_uart_dma.c](../Lessons/S6/bsp_uart_dma.c) | `Core/BSP/` |
| [uart_task.c](../Lessons/S6/uart_task.c) | 替换 `Core/App/uart_task.c` |

延续 S5 的 `app.c`、`app_shared.h`。把根 CMake 中的阶段改为 6，再启用 UART HAL：

```cmake
target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    Core/BSP/ring_buffer.c
    Core/BSP/bsp_uart_dma.c
    Drivers/STM32F1xx_HAL_Driver/Src/stm32f1xx_hal_uart.c
)
target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE
    STUDY_STAGE=6
    HAL_UART_MODULE_ENABLED
)
```

这是应有的条目；已经存在的项不重复加，原 `STUDY_STAGE=5` 改成 6，不同时定义两个值。`App_Start()` 会在硬件基础初始化后调用 `BSP_UART_Init()`，随后创建三个任务。

`stm32f1xx_it.c` 的文件末尾 `USER CODE BEGIN 1` 区加入：

```c
#include "bsp_uart_dma.h"

void USART1_IRQHandler(void)
{
    BSP_UART_IRQHandler();
}

void DMA1_Channel5_IRQHandler(void)
{
    HAL_DMA_IRQHandler(&g_uart_rx_dma_handle);
}
```

两个 ISR 各保留一份。句柄名称统一为 `g_uart_handle`、`g_uart_rx_dma_handle`；任务句柄为 S5 的 `g_uart_task_handle`。

## 4. 按这个顺序读函数

### `RingBuffer_Write()` / `RingBuffer_Read()`

`head` 指向下一个写入位置，`tail` 指向下一个读出位置。`head == tail` 表示空；下一个 head 等于 tail 表示满，因此 512 个槽只能存 511 字节。满时丢弃新字节，并在 UART 层累计 `g_uart_rx_drop_count`。

本例限单核 Cortex-M3、单生产者、单消费者。head/tail 使用对齐的 16 位访问，`__DMB()` 及其编译器屏障确保先写数据再公布新位置。`volatile` 本身不构成通用的多线程队列；不要直接把这个实现移植到多核或多个生产者的场景。

### `HAL_UART_MspInit()`

HAL 首次初始化 UART 时回调它。配置 PA9 复用推挽输出、PA10 输入；DMA 用字节宽度、内存地址递增、循环模式，外设寄存器地址固定。

DMA 和 USART1 中断都设抢占优先级 6。它们不会相互抢占，共用一个搬运函数；也满足本工程调用 FreeRTOS `FromISR` API 的优先级要求。

### `BSP_UART_CopyReceivedBytes()`

`256 - DMA剩余计数` 表示当前位置；和上次位置比较，只复制新增部分，遇到末尾取模回绕。这个函数由三种事件调用：

| 事件 | 意义 | 为什么需要 |
|---|---|---|
| HT | 到达半个 DMA 缓冲 | 连续流没有空闲也能及时搬运 |
| TC | 到达末尾并回绕 | 处理缓冲后半段 |
| IDLE | RX 出现约一个字符时间的空闲 | 把不足半缓冲的尾部也及时交给任务 |

旧示例只在 IDLE 搬运，连续超过一个 DMA 缓冲可能被覆盖；现在 HT/TC 也服务接收。但这仍不是“不丢字节”的无条件保证：中断被延迟过久、任务消费不及时、Flash 擦除期间 CPU 停顿，都会造成丢失。115200-8N1 下半缓冲约 11.1ms，需要在这个量级内服务 DMA。

IDLE 标志用 HAL 的读 SR 再读 DR 序列清除。**IDLE 不是协议帧结束的充分条件**；S7 由长度决定帧，S8 会单独说明实验判帧的限制。

### `App_UartTask()`

等待通知，超时 20ms 也醒来检查；每次把当前可用字节读完并回显。S5 的采样队列仍被消费，但本阶段不发送采样帧，避免干扰回显验证。

只有这个任务调用 `BSP_UART_Send()`，所以发送不需要多个任务争用的锁。UART 错误计数 `g_uart_error_count` 增长时，先停止测试并在任务上下文重新初始化；示例没有承诺自动恢复所有硬件接收错误。

## 5. 编译、验证和排错

- [ ] 构建并重新下载，HEX 发 `48 65 6C 6C 6F`，收到完全相同字节。
- [ ] 发超过 256 字节的连续测试数据，检查 HT/TC 也进入搬运函数，而不只依赖 IDLE。
- [ ] 检查 `g_uart_rx_drop_count`、`g_uart_error_count`；分块回显时让 PC 等回显后再发下一块。
- [ ] LCD 仍刷新，说明任务会阻塞等待，未进入无延时死循环。
- [ ] 调试 ISR 时只用有限次断点；暂停 MCU 会让真实串口继续发数据，丢字节不能据此判断 DMA 算法错误。

| 现象 | 先查什么 |
|---|---|
| UART 类型未定义/链接缺函数 | `HAL_UART_MODULE_ENABLED`、HAL UART `.c`、BSP `.c` |
| 一收数据即断言 | IRQ 优先级与调度器状态检查 |
| 第一个缓冲后停止 | DMA 是否循环；HT/TC 是否由 HAL IRQ 分发 |
| 不断进入 UART IRQ | IDLE 标志是否正确清除 |
| 环形缓冲满 | 任务是否及时消费；PC 是否持续发送超过可处理速率 |

**自检：** DMA 的 256 字节缓冲与软件的 512 槽环形缓冲分别解决什么问题？通知传的是数据还是“有事可做”的信号？完成后进入 [S7](LEARN_S7_自定义协议.md)。
