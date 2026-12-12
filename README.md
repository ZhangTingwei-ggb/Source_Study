# Source_Study：STM32 分阶段学习工程

当前学习进度是 **S4：DHT11 + ADC 采样**。工程基于 STM32F103ZET6、72MHz、原生 FreeRTOS、HAL TIM1 时基和 FSMC LCD。

先读 [S1～S4 学习路线与代码规范](Docs/LEARN_S1-S4_学习路线.md)，再按 [S4 传感器教程](Docs/LEARN_S4_传感器.md) 逐步读代码、烧录验证。完整课程在 [总索引](Docs/LEARN_教程_总索引.md)。

## 当前固件的行为

| 模块/任务 | 当前工作 | 在哪里验证 |
|---|---|---|
| `BSP_ADC_Init()` | 调度器启动前初始化 ADC1_IN1（PA1）并校准 | ADC 句柄 `s_adc_handle.Instance` 为 ADC1 |
| `App_SensorTask` | 初始化 DHT11，每轮读温湿度和电位器，完成后等待 2 秒 | `s_sensor_debug` |
| `App_LcdTask` | 初始化 LCD，显示固定标题和占位符，LED0 每秒翻转 | LCD 和 LED0 |
| `App_UartTask` | 保留第三个任务，仅累计心跳 | `s_uart_heartbeat_count` |

LCD 的实时数字和计数通过 S5 的队列接入；UART 外设从 S6 开始。当前屏幕保持 `Status: WAIT` 和占位符是预期行为。KEY_UP 仍可切背光，KEY1/KEY0 保留点灯练习。

## 构建与调试

在已经配置 CMake、Ninja、ARM GCC 的终端，从本目录运行：

```powershell
cmake --preset Debug
cmake --build --preset Debug
```

固件：`build/Debug/Source_Study.elf`。使用 VS Code 的 ST-Link 调试配置，F5 下载后会停在 `main`，再按 F5 继续运行。

在 `App_SensorTask()` 循环末尾的 `vTaskDelay(...)` 设断点，展开 `s_sensor_debug`：

- `dht_ok == 1` 表示本次温湿度读取成功。
- `adc_status == HAL_OK` 表示本次 ADC 采样成功。
- `adc_raw` / `voltage_mv` 随旋钮变化；失败时保留旧值。
- `sample_count` 和两个错误计数用于判断任务是否持续工作。

不要在 DHT11 的微秒接收循环内暂停或单步。当前驱动的自动化回归工具见 [Tests/README.md](Tests/README.md)；它是维护工具，板上验证按教程完成。

## 代码约定

应用函数用 `App_` 前缀，驱动用 `DHT11_` / `BSP_ADC_` / `LCD_`；HAL、FreeRTOS、CubeMX 的规定接口保留原名称。文件私有状态用 `s_`，局部变量使用小写下划线，时间和电压写明 `_ms` / `_us` / `_mv` 单位。源码注释用英文，教学解释用中文。

`Core/BSP` 保存手写驱动；`main.c` 的手写内容保留在 CubeMX `USER CODE` 区域。重新生成后，仍需按 S2 检查 `stm32f1xx_it.c`，保证 SVC/PendSV/SysTick 由 FreeRTOS 移植层提供且没有重复定义。

相邻的 `Source` 用于原工程对照，`Front_Light` 是后续 CAN 方向的另一份练习；本工程的当前学习内容以这里的 S4 实现和教程为准。
