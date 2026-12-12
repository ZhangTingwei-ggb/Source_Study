# S5：把采样交给显示任务

> 前置：S4 的两种传感器都已在调试器验证。目标：LCD 实时显示、采样失败可见，并理解队列与快照的区别。
> 所有阶段统一采用 `App_SensorTask`、`App_LcdTask`、`App_UartTask`。代码注释用英文，原理和操作用中文。

## 1. 先看数据怎样流动

```mermaid
flowchart LR
    S[App_SensorTask] -->|overwrite, depth 1| D[g_display_queue]
    D --> L[App_LcdTask]
    S -->|send, depth 5| U[g_uart_queue]
    U --> T[App_UartTask]
    S -->|short critical section| G[s_latest_sample]
    G -->|App_GetLatestSample| M[S8 Modbus]
```

显示只关心最新值，所以显示队列深度为 1；`xQueueOverwrite()` 用新样本覆盖未显示的旧样本。上传队列允许积压 5 个样本，但满了就记录丢弃次数，采样不等待串口。

队列复制的是整份 `SensorData_t`，不是指向任务局部变量的地址。`s_latest_sample` 则是另一个共享对象，写入和读取都通过相同的短临界区保护，避免混到两次采样的数据。`volatile` 不能替代这份保护。

## 2. 完整文件与工程接入

完整、可手敲的文件都在下面，打开文件对照中文说明学习。每个文件只有一份正文，后面章节继续沿用。

| 完整示例 | 手写到自己的工程 | 用途 |
|---|---|---|
| [app_shared.h](../Lessons/S5/app_shared.h) | `Core/App/app_shared.h` | 样本类型、队列句柄、应用接口 |
| [app.c](../Lessons/S5/app.c) | `Core/App/app.c` | 采样、显示、快照、任务创建 |
| [uart_task.c](../Lessons/S5/uart_task.c) | `Core/App/uart_task.c` | S5 的第三任务，先消费样本 |

先按 [示例接入说明](../Lessons/README.md) 整理 `main.c`：把旧的内嵌任务定义从用户区移除，加入 `app_shared.h`，在 `MX_GPIO_Init()`、`MX_FSMC_Init()` 后调用一次 `App_Start()`。错误钩子、时钟、GPIO、FSMC 和中断回调继续保留。

```c
/* USER CODE BEGIN Includes */
#include "FreeRTOS.h"
#include "task.h"
#include "app_shared.h"
/* USER CODE END Includes */

/* USER CODE BEGIN 2 */
App_Start();
/* USER CODE END 2 */
```

这里的两个代码块分别放进对应区域，不是连在一起粘贴到文件末尾。`App_Start()` 已经初始化 ADC、创建队列和任务、启动调度器，`main()` 不再重复做这些事。

根 CMake 的现有列表追加：

```cmake
target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    Core/App/app.c
    Core/App/uart_task.c
)
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE Core/App)
target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE STUDY_STAGE=5)
```

`STUDY_STAGE` 用于让同一份 `app.c` 按阶段启用已经写好的模块。以后把数字改成当前阶段，始终只保留一个定义。当前根工程仍是 S4；`Lessons` 中的文件不会自动加入固件。

## 3. 先认识数据，再读函数

| 字段 | 含义 | 单位/示例 |
|---|---|---|
| `temp_x10` | 温度的十倍整数 | 235 = 23.5℃ |
| `humi_x10` | 相对湿度的十倍整数 | 450 = 45.0% |
| `volt_mv` | 电位器电压 | 毫伏 |
| `valid` | 本次 DHT11 是否成功 | 1 成功，0 失败 |
| `adc_valid` | 本次 ADC 是否成功 | 与 DHT11 状态独立 |
| `timestamp` | 当前 RTOS 节拍 | 当前配置下 1 tick = 1ms |

本例按 S4 的 DHT11 整数读数乘 10；结构体用十倍值是为了统一表示方式，不代表传感器因此获得了 0.1℃ 精度。

### `App_SensorTask()`：每轮产生一个完整样本

顺序是：清零本轮数据 → 读 DHT11 → 读 ADC → 写时间戳 → 发布 → 延时。任一传感器失败仍发布本轮状态，屏幕才能显示错误。

```c
if (BSP_ADC_TryReadRaw(&raw) == HAL_OK)
{
    sample.volt_mv = BSP_ADC_ToMillivolt(raw);
    sample.adc_valid = 1U;
}
```

S4 曾为了调试保留上次好值；S5 每轮从零创建数据包，用有效标志明确区分失败。上层不得把失败样本中的零值当作真实测量值。

### `App_PublishSample()`：一次采样，三种去向

短临界区只复制快照；退出后才操作队列。禁止把 DHT11 读取、ADC 等待、LCD 绘制或 Flash 操作塞进这个临界区。`s_uart_drop_count` 让队列满时的丢样可观察。

### `App_LcdTask()`：阻塞等新数据，然后覆盖读数

初始化 LCD 只做一次。任务在 `xQueueReceive(..., portMAX_DELAY)` 等待，没有新样本时让出 CPU；收到样本才刷新。

在当前 0～99.9 范围内，温湿度字符串固定 6 字符。失败用同宽占位符，状态固定 12 字符，计数固定 14 字符；计数在 9999 饱和，避免 `%lu` 超过最小宽度后把文字挤出屏幕。

```c
(void)snprintf(text, sizeof(text), "OK:%-4lu E:%-4lu", ok_count, error_count);
```

`%-4lu` 是最小宽度，不是最多四位。本例先限制计数再格式化。左边距为 12、字体宽 16，因此一行能安全放 `floor((240-12)/16)=14` 字符；从 x=0 开始时才有 15 个字符位置。

### `App_Start()`：准备成功后才调度

队列必须在任务运行前创建；每个 `xTaskCreate()` 检查 `pdPASS`。栈深度 256 的单位是字，Cortex-M3 上为 1024 字节。`App_Start()` 正常不返回；如果调度器启动失败，进入 `Error_Handler()`。

## 4. 编译和验证

```powershell
cmake --preset Debug
cmake --build --preset Debug
```

重新烧录，按 F5 继续运行。调试断点放在 `App_PublishSample()` 之后，查看样本和队列句柄；不要在 DHT11 收位循环内暂停。

- [ ] LCD 的温湿度与电压随环境、旋钮变化。
- [ ] DHT11 无响应时显示温湿度错误，ADC 电压仍按自身状态显示。
- [ ] `Status: OK` 要求两种采样都成功，失败样本计入 E。
- [ ] 显示队列深度 1，上传队列深度 5，没有在采样任务等待队列空位。
- [ ] 修改计数到 9999 后仍不越过右边界。
- [ ] `App_GetLatestSample()` 与写快照都使用临界区，外部不直接读取内部结构体。

| 现象 | 优先检查 |
|---|---|
| `Status: WAIT` 一直不动 | 采样任务是否创建、显示队列是否收到数据 |
| 同名函数重复定义 | `main.c` 的旧任务是否已移除；是否同时编译两份 `uart_task.c` |
| 右边残留旧字 | 新字符串是否更短；计数是否超过四位 |
| 入任务即失败 | ADC 初始化是否完成；DHT11 初始化是否在任务上下文 |

**自检：** 为什么显示队列只能用深度 1 配合 `xQueueOverwrite()`？为什么快照只允许一个写者也仍需要保护读取？能回答并完成验证，再进入 [S6](LEARN_S6_串口DMA.md)。
