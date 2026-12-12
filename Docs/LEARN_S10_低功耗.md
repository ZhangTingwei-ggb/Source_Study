# S10：受控 Stop 实验与 RTOS 的边界

> 前置：S9 正常采样、显示和通信。目标：理解 CPU 睡眠、RTC 唤醒和系统时钟恢复。先完成独立受控实验，再考虑持续运行系统的低功耗协调。

## 1. 先纠正一个调用位置

不能把“采样任务进入 Stop 两秒”直接等同于“整个三任务系统空闲两秒”。显示任务可能正在写 FSMC，串口可能正在发送，SysTick/TIM1 也可能立即唤醒 WFI。只关几个外设时钟会让其他任务访问不可用硬件。

本章完整示例因此安排在 **调度器启动之前、ADC/UART 工作之前**，做一次受控 Stop，然后恢复时钟并启动正常应用。持续采样循环仍保留 `vTaskDelay()`，不承诺 Stop 期间串口持续收发。

## 2. 完整文件和调用顺序

手写 [bsp_lowpower.h](../Lessons/S10/bsp_lowpower.h)、[bsp_lowpower.c](../Lessons/S10/bsp_lowpower.c) 到 `Core/BSP/`。阶段宏改为 10，添加 RTC HAL：

```cmake
target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    Core/BSP/bsp_lowpower.c
    Drivers/STM32F1xx_HAL_Driver/Src/stm32f1xx_hal_rtc.c
    Drivers/STM32F1xx_HAL_Driver/Src/stm32f1xx_hal_rtc_ex.c
)
target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE HAL_RTC_MODULE_ENABLED)
```

在 `main.c` 的用户 include 区加入 `bsp_lowpower.h`，`USER CODE BEGIN 2` 调用：

```c
BSP_LP_Init();
(void)BSP_LP_EnterStopSec(2U);
App_Start();
```

前面仍需完成 HAL、72MHz、GPIO、FSMC 基础初始化。`App_Start()` 才启动 ADC/UART 和任务。本例有调度器状态检查，运行任务中调用 Stop 会返回失败。

`stm32f1xx_it.c` 用户区加入：

```c
#include "bsp_lowpower.h"

void RTC_Alarm_IRQHandler(void)
{
    HAL_RTC_AlarmIRQHandler(&g_rtc_handle);
}
```

RTC 由 BSP 配置，CubeMX 不再生成第二套 RTC 初始化。板上有 32.768kHz LSE 时优先使用；启动失败则显式检查 LSI 启动，再回退。切换 RTC 时钟源可能复位备份域，本实验会重置时间，不承担跨复位日历保持。

## 3. 按五步读 `BSP_LP_EnterStopSec()`

1. **读当前 RTC 秒数，计算绝对闹钟。** F1 RTC 底层是计数器，HAL 提供时分秒接口；不要套用其他 STM32 系列“必须读日期才能解锁时间影子寄存器”的解释。
2. **暂停会导致立即唤醒的时基。** 保存 SysTick 状态、暂停 HAL TIM1 节拍；当前没有运行的任务和 UART 流量。
3. **清标志并 WFI。** 短暂使用 PRIMASK 延迟处理中断，已使能的挂起中断仍能唤醒 WFI，避免“中断已经处理完才睡下”的窗口。
4. **恢复时基、放行 ISR，再重建 72MHz。** HAL 的时钟启动等待需要可前进的时基，因此先恢复 TIM1；随后 `SystemClock_Config()` 恢复 HSE/PLL。
5. **停止闹钟并检查唤醒原因。** `HAL_RTC_AlarmAEventCallback()` 标记真正的 RTC 唤醒；其他中断提前唤醒不假装睡满两秒。

RTC 秒级闹钟相对于当前秒边界量化，并不保证精确睡眠 2.000 秒。LSI 的频率误差还会进一步影响实测时间。

## 4. 三种等待的区别

| 做法 | 谁暂停 | 时钟/资源 | 适合什么 |
|---|---|---|---|
| `vTaskDelay()` | 当前任务 | 调度器、外设仍运行 | 任务周期和让出 CPU |
| Sleep/WFI | CPU | 可保留外设时钟 | 中断驱动系统的空闲等待 |
| Stop | CPU 和主时钟 | 需安排唤醒并恢复主时钟 | 已协调好资源的低功耗窗口 |

RTOS 系统要持续进入 Stop，应从空闲路径或电源管理任务协调：确认无就绪工作、UART TX 完成、RX 的唤醒策略、LCD 不再访问、外设状态可恢复，再停节拍、原子进入、恢复时钟并补偿内核时间。这是另一个系统设计步骤，不用一行任务延时替换来跳过。

## 5. 功耗与验证

先烧录，脱离持续调试后测量。电流表串联在明确的供电支路，避免量程、压降和旁路供电改变结果；测整块板时 CH340、稳压器、LCD 背光也在耗电，不能直接套 MCU 数据手册的 µA 数值。

| 项目 | 自己填写 |
|---|---|
| 实际供电支路、仪表与量程 | ____ |
| Run 稳态电流 | ____ |
| Stop 窗口电流 | ____ |
| 唤醒到正常采样的时间 | ____ |

- [ ] 复位后先出现受控等待，再正常启动应用。
- [ ] RTC 回调确实触发；Stop 返回值来自实际 RTC，而非直接返回请求秒数。
- [ ] 恢复后 `SystemCoreClock == 72000000`，DHT11、ADC、LCD 和 UART 正常。
- [ ] 任务中误调该实验函数会被拒绝。
- [ ] 测量记录说明测的是 MCU 支路还是整板，不预设一定下降到 µA。

完成后进入 [S11](LEARN_S11_裁剪.md)，用实际内存和栈余量决定资源配置。
