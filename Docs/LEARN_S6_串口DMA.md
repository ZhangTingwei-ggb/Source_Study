# S6　串口 DMA + 空闲中断 + 环形缓冲

> **依赖阶段**：S5（三任务数据管道与 UI）已跑通验证清单。
> 你的工程：`D:\STM32CubeMX-6.11.1-Win\project\Source_Study\`；
> 原工程 `Source\` 只作对照答案，**不要改原工程**。
> 本阶段文件全部放在 `Source_Study\Core\BSP\` 和 `Core\Src\`。

---

## S6.0 这一关的目标

让 `UartTask` 从 S5 的空壳变成真正能收发的任务：

1. USART1（PA9/PA10）以 115200-8-N-1 工作；
2. 接收走 **DMA1_Channel5 循环模式**，CPU 不逐字节中断；
3. 一帧结束由 **IDLE 空闲中断**识别，把 DMA 里新到的字节搬进 **ring 缓冲**；
4. 中断用 `vTaskNotifyGiveFromISR` 唤醒 `UartTask`，任务用 `ulTaskNotifyTake` 睡眠等待；
5. 发送用轮询 `HAL_UART_Transmit`（同一时刻只有 `UartTask` 发，不需要加锁）。

跑通后的物理现象：串口助手发什么，板子原样回什么（S6 验证用回环），且快速多帧不丢字节。S7 起，这个通道改成自定义协议；S8 起，同一通道再叠加 Modbus。

数据通路（先记住这张图，后面两关都建立在它上面）：

```
PC 串口助手 ──USB/CH340──> PA10(RX)
      DMA1_Channel5 循环搬进 dma_buf[256]
      ↓ 总线空闲 → USART1 IDLE 中断
      ↓ 计算新到字节数 → RingBuf_Write 进 rx_ring[512]
      ↓ vTaskNotifyGiveFromISR 唤醒 UartTask
      ↓ ulTaskNotifyTake 返回 → BSP_UART_ReadBytes 取字节 → 组帧/发送
```

---

## S6.1 硬件怎么接

| 对象 | 接法 | 本阶段是否要动 |
|---|---|---|
| 板载 USB 口 | 接 PC，CH340 直连 USART1（PA9=TX / PA10=RX） | **要接**（既是供电也是串口） |
| ST-Link | SWDIO / SWCK / GND / 3.3V → 板载调试排针 | 已接，不用动 |
| LCD / DHT11 / 电位器 | S3～S5 已接好 | 不用动 |

**本阶段不需要任何额外接线**：精英板 V2 的 CH340 已经焊在板子上，TX/RX 已经连到 PA9/PA10。
串口助手参数：**115200 波特率、8 数据位、1 停止位、无校验、无流控**，勾选"十六进制发送/显示"方便后面看帧。

> 供电仍然是二选一：ST-Link 的 3.3V **或**板载 USB，不要两路同时怼。

---

## S6.2 CubeMX 配置（关键：故意不配 USART1/DMA）

**本阶段不要动 `Source_Study.ioc`**。保持 S5 的配置（时钟 72MHz、TIM1 时基、GPIO/FSMC、FreeRTOS）直接 Generate 即可。原因：

1. **USART1 和 DMA1_Channel5 故意不在 .ioc 里**，初始化全在 `bsp_uart_dma.c` 手写。CubeMX 重新生成工程时不会冲掉 BSP 目录，这是原工程的刻意设计（README 第 8 节、Backend_Modules.md 第 6 节都写了）。
2. 如果你之前在 CubeMX 里顺手配过 USART1/DMA，那 `.ioc` 会生成 `MX_USART1_UART_Init()` 并在 `main()` 里调用。此时**必须在 CubeMX 里把 USART1/DMA 删掉并重新 Generate，或者注释掉 `MX_USART1_UART_Init()` 调用**，否则会出现"同一外设初始化两遍"：`huart1` 被覆盖、DMA 被重新配置，现象是时通时不通。
3. **中断优先级必须是 6**（数值 ≥5 才归 FreeRTOS 管）。本阶段的两个中断在 BSP 里设：

```c
HAL_NVIC_SetPriority( DMA1_Channel5_IRQn, 6, 0 );
HAL_NVIC_SetPriority( USART1_IRQn,        6, 0 );
```

   如果留成默认的 0，从中断里调 `vTaskNotifyGiveFromISR` 会触发 `configASSERT`，一收数据就死机。

4. `stm32f1xx_it.c` 里 SVC/PendSV/SysTick 保持 S2 的处理（这三个由 FreeRTOS 端口提供，不能重定义）。CubeMX 每次重新生成都可能把它们加回来，**重新生成后要再删一次**。

---

## S6.3 你要亲手敲的代码（完整）

> 敲法：下面 4 个 BSP 文件整份敲进 `Source_Study\Core\BSP\`。`#include "main.h"` 依赖 Core/Inc，S1 已存在。

### 文件 1：`Core/BSP/ring_buffer.h`（整份敲）

```c
#ifndef __RING_BUFFER_H
#define __RING_BUFFER_H

#include <stdint.h>

/* 单生产者(串口DMA空闲中断)单消费者(协议任务)环形缓冲,
 * 头尾指针读写天然互斥, 不用加锁。 */
typedef struct
{
    uint8_t          *buf;
    uint16_t          size;
    volatile uint16_t head;     /* 写指针, 中断里动 */
    volatile uint16_t tail;     /* 读指针, 任务里动 */
} RingBuf_t;

void     RingBuf_Init( RingBuf_t *r, uint8_t *storage, uint16_t size );
int      RingBuf_Write( RingBuf_t *r, uint8_t b );   /* 0=成功, -1=满(丢弃) */
int      RingBuf_Read( RingBuf_t *r, uint8_t *b );   /* 0=成功, -1=空 */
uint16_t RingBuf_Available( const RingBuf_t *r );

#endif /* __RING_BUFFER_H */
```

### 文件 2：`Core/BSP/ring_buffer.c`（整份敲）

```c
#include "ring_buffer.h"

void RingBuf_Init( RingBuf_t *r, uint8_t *storage, uint16_t size )
{
    r->buf  = storage;
    r->size = size;
    r->head = 0U;
    r->tail = 0U;
}

int RingBuf_Write( RingBuf_t *r, uint8_t b )
{
    uint16_t next = ( uint16_t )( ( r->head + 1U ) % r->size );

    if( next == r->tail )
    {
        return -1;  /* 满了, 直接丢, 不覆盖旧数据 */
    }

    r->buf[ r->head ] = b;
    r->head = next;
    return 0;
}

int RingBuf_Read( RingBuf_t *r, uint8_t *b )
{
    if( r->head == r->tail )
    {
        return -1;  /* 空 */
    }

    *b      = r->buf[ r->tail ];
    r->tail = ( uint16_t )( ( r->tail + 1U ) % r->size );
    return 0;
}

uint16_t RingBuf_Available( const RingBuf_t *r )
{
    if( r->head >= r->tail )
    {
        return ( uint16_t )( r->head - r->tail );
    }

    return ( uint16_t )( r->size - r->tail + r->head );
}
```

**要点**：`head` 只在中断里动、`tail` 只在任务里动，所以不用互斥量。判满是"下一个位置 == tail"，因此 512 字节数组实际最多存 **511** 字节，永远留一个空位区分"满"和"空"。满了直接丢新字节，不覆盖旧数据。

### 文件 3：`Core/BSP/bsp_uart_dma.h`（整份敲）

```c
#ifndef __BSP_UART_DMA_H
#define __BSP_UART_DMA_H

#include "main.h"

/* USART1(PA9/PA10) + DMA1_Channel5 循环接收 + 空闲中断, 文档 5.1 的 bsp_uart_dma。
 * 中断把字节搬进 ring 缓冲, 协议任务负责组帧。发送用轮询, 同一时刻只有一个
 * 任务(UartTask)会发, 不用加锁。
 *
 * 注意: 文档写 Modbus 用 9600, 但板上只有一个 USART1, 和自定义协议复用,
 * 所以统一跑 115200, Modbus 主站那边也要设 115200。 */

#define UART_RX_DMA_SIZE    256U
#define UART_RING_SIZE      512U

extern UART_HandleTypeDef huart1;
extern DMA_HandleTypeDef  hdma_usart1_rx;

void     BSP_UART_Init( uint32_t baud );
int      BSP_UART_Send( const uint8_t *data, uint16_t len );  /* 1=成功 */
uint16_t BSP_UART_ReadBytes( uint8_t *dst, uint16_t max );    /* 任务侧取数 */

/* 在 USART1_IRQHandler 里调, 处理 IDLE 组帧 + HAL 中断后半段。it.c 里声明。 */
void BSP_UART_IdleIsr( void );

#endif /* __BSP_UART_DMA_H */
```

### 文件 4：`Core/BSP/bsp_uart_dma.c`（整份敲）

```c
#include "bsp_uart_dma.h"
#include "ring_buffer.h"
#include "FreeRTOS.h"
#include "task.h"

UART_HandleTypeDef huart1;
DMA_HandleTypeDef  hdma_usart1_rx;

/* uartTaskHandle 在 main.c 里定义, 调度器启动前是 NULL, 中断里要判空。 */
extern TaskHandle_t uartTaskHandle;

static uint8_t   dma_buf[ UART_RX_DMA_SIZE ];
static uint8_t   ring_storage[ UART_RING_SIZE ];
static RingBuf_t rx_ring;
static uint16_t  dma_old_pos = 0U;

/* CubeMX 没配 USART1/DMA, Msp 全手写, 覆盖 HAL 弱函数。 */
void HAL_UART_MspInit( UART_HandleTypeDef *huart )
{
    GPIO_InitTypeDef gpio = { 0 };

    if( huart->Instance != USART1 )
    {
        return;
    }

    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_USART1_CLK_ENABLE();
    __HAL_RCC_DMA1_CLK_ENABLE();

    /* PA9 TX 推挽复用, PA10 RX 浮空输入 */
    gpio.Pin   = GPIO_PIN_9;
    gpio.Mode  = GPIO_MODE_AF_PP;
    gpio.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init( GPIOA, &gpio );

    gpio.Pin  = GPIO_PIN_10;
    gpio.Mode = GPIO_MODE_INPUT;
    gpio.Pull = GPIO_NOPULL;
    HAL_GPIO_Init( GPIOA, &gpio );

    /* USART1_RX -> DMA1 Channel5, 循环 + 字节搬运 */
    hdma_usart1_rx.Instance                 = DMA1_Channel5;
    hdma_usart1_rx.Init.Direction           = DMA_PERIPH_TO_MEMORY;
    hdma_usart1_rx.Init.PeriphInc           = DMA_PINC_DISABLE;
    hdma_usart1_rx.Init.MemInc              = DMA_MINC_ENABLE;
    hdma_usart1_rx.Init.PeriphDataAlignment = DMA_PDATAALIGN_BYTE;
    hdma_usart1_rx.Init.MemDataAlignment    = DMA_MDATAALIGN_BYTE;
    hdma_usart1_rx.Init.Mode                = DMA_CIRCULAR;
    hdma_usart1_rx.Init.Priority            = DMA_PRIORITY_HIGH;
    HAL_DMA_Init( &hdma_usart1_rx );
    __HAL_LINKDMA( huart, hdmarx, hdma_usart1_rx );

    /* FreeRTOS 能管的中断优先级数值 >= 5, 这里用 6 */
    HAL_NVIC_SetPriority( DMA1_Channel5_IRQn, 6, 0 );
    HAL_NVIC_EnableIRQ( DMA1_Channel5_IRQn );

    HAL_NVIC_SetPriority( USART1_IRQn, 6, 0 );
    HAL_NVIC_EnableIRQ( USART1_IRQn );
}

void BSP_UART_Init( uint32_t baud )
{
    RingBuf_Init( &rx_ring, ring_storage, UART_RING_SIZE );
    dma_old_pos = 0U;

    huart1.Instance          = USART1;
    huart1.Init.BaudRate     = baud;
    huart1.Init.WordLength   = UART_WORDLENGTH_8B;
    huart1.Init.StopBits     = UART_STOPBITS_1;
    huart1.Init.Parity       = UART_PARITY_NONE;
    huart1.Init.Mode         = UART_MODE_TX_RX;
    huart1.Init.HwFlowCtl   = UART_HWCONTROL_NONE;
    huart1.Init.OverSampling = UART_OVERSAMPLING_16;
    HAL_UART_Init( &huart1 );

    HAL_UART_Receive_DMA( &huart1, dma_buf, UART_RX_DMA_SIZE );
    __HAL_UART_ENABLE_IT( &huart1, UART_IT_IDLE );
}

int BSP_UART_Send( const uint8_t *data, uint16_t len )
{
    if( data == NULL || len == 0U )
    {
        return 0;
    }

    return ( HAL_UART_Transmit( &huart1, ( uint8_t * ) data, len, 100U ) == HAL_OK ) ? 1 : 0;
}

uint16_t BSP_UART_ReadBytes( uint8_t *dst, uint16_t max )
{
    uint16_t n = 0U;
    uint8_t  b;

    while( n < max && RingBuf_Read( &rx_ring, &b ) == 0 )
    {
        dst[ n++ ] = b;
    }

    return n;
}

void BSP_UART_IdleIsr( void )
{
    /* 先处理空闲: 总线静默一帧时间 = 一帧收完, 把 DMA 新到的数据推进 ring */
    if( __HAL_UART_GET_FLAG( &huart1, UART_FLAG_IDLE ) != RESET )
    {
        __HAL_UART_CLEAR_IDLEFLAG( &huart1 );

        uint16_t pos = ( uint16_t )( UART_RX_DMA_SIZE -
                                     __HAL_DMA_GET_COUNTER( &hdma_usart1_rx ) );

        while( dma_old_pos != pos )
        {
            RingBuf_Write( &rx_ring, dma_buf[ dma_old_pos ] );
            dma_old_pos = ( uint16_t )( ( dma_old_pos + 1U ) % UART_RX_DMA_SIZE );
        }

        /* 唤醒 UartTask 组帧, 调度器没起时不调(上电瞬间可能有杂字节) */
        if( uartTaskHandle != NULL && xTaskGetSchedulerState() == taskSCHEDULER_RUNNING )
        {
            BaseType_t woken = pdFALSE;
            vTaskNotifyGiveFromISR( uartTaskHandle, &woken );
            portYIELD_FROM_ISR( woken );
        }
    }

    HAL_UART_IRQHandler( &huart1 );
}
```

**机制拆解（务必看懂，S7/S8 都靠它）：

- `HAL_UART_Receive_DMA(..., dma_buf, 256)` 启动后，硬件自己把 RX 字节往 `dma_buf` 里填；`DMA1_Channel5` 配成 `DMA_CIRCULAR`，写到末尾自动回绕到 0。
- `__HAL_DMA_GET_COUNTER()` 返回"还剩多少字节没搬"，所以**已搬字节数 = 256 − 剩余**。这就是 `pos`。
- `dma_old_pos` 记录上次搬到哪儿了。IDLE 中断里从 `dma_old_pos` 一路搬到 `pos`（取模回绕），保证不重不漏。
- **IDLE 标志必须先清再读 DMA 计数字节**。`__HAL_UART_CLEAR_IDLEFLAG` 这个宏会先读 SR 再读 DR，这是 F1 清 IDLE 的标准顺序；清晚了/忘了清，中断会反复进，串口直接卡死。
- 中断只搬字节 + 发通知，**不做协议解析**；协议解析留给任务上下文，避免在中断里待太久。
- `uartTaskHandle != NULL && xTaskGetSchedulerState() == taskSCHEDULER_RUNNING` 这道双保险必须有：上电到 `vTaskStartScheduler()` 之间也可能来杂字节，那时任务句柄还是 NULL，直接调 `xxxFromISR` 会崩。
- 发送是 `HAL_UART_Transmit` 轮询，超时 100ms。只有 `UartTask` 会调用它，所以不用互斥量。

### 文件 5：`Core/Src/stm32f1xx_it.c` 里追加的中断段

**精确位置**：文件末尾的 `/* USER CODE BEGIN 1 */` 与 `/* USER CODE END 1 */` 之间（S5 的 it.c 里这个区段是空的）。把下面整段塞进这两个标记之间：

```c
/* USER CODE BEGIN 1 */

/* USART1 + DMA1 Ch5 (串口 DMA 接收) 中断。handles 在 bsp_uart_dma.c 里。
 * CubeMX 没配这两个外设, 这里手写, regenerate 冲不掉(USER CODE 段保留)。 */
extern UART_HandleTypeDef huart1;
extern DMA_HandleTypeDef  hdma_usart1_rx;
void BSP_UART_IdleIsr( void );

void USART1_IRQHandler( void )
{
    BSP_UART_IdleIsr();
}

void DMA1_Channel5_IRQHandler( void )
{
    HAL_DMA_IRQHandler( &hdma_usart1_rx );
}

/* USER CODE END 1 */
```

> 原工程同一区段后面还有 `RTC_Alarm_IRQHandler`（S10 低功耗才用），本阶段先不加，S10 再补。
> `extern` 声明放在 USER CODE 区，CubeMX 重新生成不会删；千万不要把它写进 `/* Private includes */` 之外的自动生成区。

---

## S6.4 `main.c` 中要替换/追加的精确代码段

> S5 的 `main.c` 里已经 `xTaskCreate( UartTask, "uart", ... )`，只是函数体是空壳。
> 本阶段**只改 include、宏和 UartTask 函数体**，不重复贴整份 main.c。

### (1) `/* USER CODE BEGIN Includes */` 里追加一行

```c
#include "bsp_uart_dma.h"
```

（`app_shared.h` 里已声明 `extern TaskHandle_t uartTaskHandle;`，S5 已有，不必重复加。）

### (2) `/* USER CODE BEGIN PD */` 里追加

```c
/* USART1 单串口波特率: 自定义协议和 Modbus 共用 115200 */
#define UART_BAUD               115200U
#define UART_TASK_STACK_DEPTH   256U
```

### (3) `/* USER CODE BEGIN PV */` 里确认有这一行（S5 一般已定义，没有才加）

```c
TaskHandle_t uartTaskHandle = NULL;   /* IDLE 中断里通知用, 必须在调度器前是 NULL */
```

### (4) 把 S5 的空壳 `UartTask` 函数体整段替换为（放在 `/* USER CODE BEGIN 0 */` 内）

```c
/**
  * @brief  Uart task: S6 阶段先做"收到什么回什么"的回环验证
  * @note   S7 会换成自定义协议, S8 再叠加 Modbus 分流
  */
static void UartTask( void *argument )
{
    uint8_t rx[ 64 ];

    ( void ) argument;

    for( ;; )
    {
        /* 等 IDLE 中断的通知; 20ms 超时兜底, 防止漏中断后任务彻底睡死 */
        ulTaskNotifyTake( pdTRUE, pdMS_TO_TICKS( 20 ) );

        uint16_t n = BSP_UART_ReadBytes( rx, sizeof( rx ) );

        if( n > 0U )
        {
            BSP_UART_Send( rx, n );   /* 轮询发送, 只有本任务会发 */
        }
    }
}
```

### (5) `/* USER CODE BEGIN 2 */` 里，在 `vTaskStartScheduler()` **之前**追加初始化

```c
  BSP_UART_Init( UART_BAUD );   /* DMA 循环接收 + 空闲中断; 中断里已判调度器状态 */
```

顺序必须是：`MX_GPIO_Init()` → `BSP_UART_Init()` → `xTaskCreate(...)` → `vTaskStartScheduler()`。
原因：`HAL_UART_Init` 内部会调 `HAL_UART_MspInit`（我们手写的那个），必须在中断真正来之前把 GPIO/DMA/NVIC 配好。

---

## S6.5 `CMakeLists.txt` 追加

在根 `CMakeLists.txt` 的 `target_sources(${CMAKE_PROJECT_NAME} PRIVATE ...)` 里的"板级驱动 BSP"区块追加两行（位置参考原工程 CMakeLists.txt 第 70～73 行）：

```cmake
    Core/BSP/bsp_uart_dma.c
    Core/BSP/ring_buffer.c
```

同时确认 `target_include_directories(...)` 里已有 `Core/BSP`（S4 加过），否则 `bsp_uart_dma.h` 找不到。
后面 S7/S8/S9 还会在同一区块继续追加 `.c`，现在先加这两条。

---

## S6.6 编译、烧录

```powershell
cd D:\STM32CubeMX-6.11.1-Win\project\Source_Study
cmake --preset Debug
cmake --build --preset Debug
arm-none-eabi-size build\Debug\Source_Study.elf
```

烧录二选一（ST-Link 直插电脑 USB 口，别插扩展坞）：

- VS Code + Cortex-Debug：F5 下载后停在 `main`，**再按一次 F5** 才继续运行；
- 命令行：`openocd -f interface/stlink.cfg -f target/stm32f1x.cfg -c "program build/Debug/Source_Study.elf verify reset exit"`。

---

## S6.7 验证清单（逐条打勾）

1. 串口助手打开 CH340 对应 COM 口，115200-8-N-1，勾选"显示十六进制"和"发送新行"**关闭**。
2. 板子复位，发送 `48 65 6C 6C 6F`（ASCII `Hello`），窗口应原样回显 `Hello`。
3. 连续发送多帧，每帧 100～200 字节、帧间停顿 > 2ms：每帧都能完整回显，没有缺字节。
   > 本实现的 ring 只在 IDLE 时填充，所以**一次 IDLE 之前不要超过 256 字节**（`UART_RX_DMA_SIZE`）。串口助手手写/循环发送时注意每批的长度。
4. 用调试器在 `USART1_IRQHandler` 打断点，发一帧应该恰好进一次（而不是一直进）——验证 IDLE 标志清对了。
5. 观察 LCD：三行读数照常刷新，说明 `UartTask` 没有把 CPU 占死（它在 `ulTaskNotifyTake` 上睡眠、不轮询）。
6. 快速拨动电位器/捂 DHT11，串口回环仍然正常——说明三任务共存没问题。

---

## S6.8 常见坑

| 现象 | 原因 / 处理 |
|---|---|
| 串口完全没收发 | 波特率不是 115200；CH340 驱动没装；ST-Link 和 USB 同时供电；PA9/PA10 被 CubeMX 配置过又和 BSP 冲突 |
| 一进中断就死循环、任务不跑 | IDLE 标志没清或清的顺序不对。必须用 `__HAL_UART_CLEAR_IDLEFLAG`（先读 SR 再读 DR），且在读 DMA 计数器**之前**清 |
| 一收数据就 `configASSERT` / HardFault | 中断优先级不是 6。FreeRTOS 要求中断优先级数值 ≥5；`vTaskNotifyGiveFromISR` 只能在这种中断里调 |
| 调度器启动前一收字节就崩 | 少了 `uartTaskHandle != NULL && xTaskGetSchedulerState() == taskSCHEDULER_RUNNING` 判断 |
| 前 256 字节之后开始丢数据 | DMA 配成了 `DMA_NORMAL`。必须是 `DMA_CIRCULAR`，写完自动回绕 |
| 连续发一大坨数据丢字节 | 一次 IDLE 前来超过 256 字节，DMA 回绕覆盖了还没搬走的数据。分帧发，帧间留空闲 |
| ring 里读不到数据 | 忘了在 IDLE 里先清标志再算 `pos`；或 `dma_old_pos` 没跟着取模更新 |
| `undefined reference to HAL_UART_MspInit` 之类 | 把 BSP `.c` 忘了加进 CMakeLists；或 CubeMX 又生成了一份 `HAL_UART_MspInit`（HAL 弱函数被覆盖冲突），删掉 CubeMX 那份 |
| CubeMX 重新生成后串口失效 | 重新生成可能把 SVC/PendSV/SysTick 或 USART1 配置加回来，按 S6.2 再删一次、检查 USER CODE 段还在 |

---

## 完成判定 + 下一步

**完成判定**：串口助手能稳定收到回环字节；多帧快速发送不丢数据；LCD 三任务照常刷新；中断优先级为 6；BSP 两个 `.c` 已加入 CMakeLists 且编译零错误。

**下一步**：进入 [S7 自定义串口协议](LEARN_S7_自定义协议.md)。把"回环"换成真正的 `AA | ID | CMD | LEN | DATA | CRC16L | CRC16H` 状态机，学会 0x01 上报 / 0x02 设置 / 0x03 查询。S7 的协议代码会用到 S9 才讲的 `Param_*` 参数接口，届时按 S7 文档开头的说明先把参数模块文件敲好即可。
