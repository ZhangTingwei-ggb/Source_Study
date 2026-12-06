# Source 项目：从零手敲学习教程（大纲）

> 项目：STM32F103 数据采集与监控终端（正点原子精英版 V2 / STM32F103ZET6）
> 环境：STM32CubeMX 6.11 + VS Code + CMake/Ninja + ARM GCC（与原工程一致）
> 目标：**你自己新建工程、亲手敲代码**，原工程 `Source/` 只作为对照答案，不直接复制。
> 状态：**本文件只有大纲**。你确认路线后，我再把每一阶段展开写进 `LEARN_教程.md`，
> 每次只展开当前阶段，扩展前你需要先跑通上一阶段。

---

## 0. 怎么用这份教程

1. 每阶段结构固定：**硬件怎么接 → CubeMX 怎么配 → 你亲手敲哪些文件/代码 → 编译烧录 → 验证现象 → 常见坑**。
2. CubeMX 自动生成的代码（时钟、GPIO、FSMC 初始化等）不用敲；文档会明确标出"生成"和"手写"的边界。
3. 每阶段都有一个**可验证的物理现象**（灯亮、屏幕出字、串口收到帧……），没跑通不要进入下一阶段。
4. 代码风格、文件分层尽量与原工程保持一致：`HAL（生成） → BSP（手写） → App（手写） → main.c 三个任务`。
5. 遇到现象不符，先查本阶段"常见坑"，再看原工程对应文件对照，不要乱改配置。

---

## 1. 硬件接线总表（一眼看完，每阶段会再细化）

精英板 V2 上大部分外设是板载的，真正需要你动手接的很少：

| 对象 | 引脚/接口 | 你要做的事 |
|---|---|---|
| ST-Link | SWDIO/SWCK/GND/3.3V | 接板载调试口；供电可由 ST-Link 或板载 USB 提供，二者选一 |
| DHT11 | PG9（单总线） | 裸传感器：VDD→3.3V、GND→GND、DATA→PG9，**DATA 与 3.3V 之间焊 4.7kΩ 上拉**；_module 模块若有上拉则免 |
| 板载电位器 | PA1（ADC1_IN1） | 板载，转旋钮即可，无接线 |
| 2.8 寸 LCD（ILI9341） | FSMC | 排线插板载 FSMC 座：16 位数据 PD0~PD15、CS=PG12(NE4)、RS=PG0(A10)、WR=PD5、RD=PD4、背光=PB0（高电平亮） |
| USART1 | PA9(TX)/PA10(RX) | 板载 CH340 直连 PC USB，串口助手 115200-8-N-1；不需要 USB-TTL 转接 |
| LED0 / LED1 | PB5 / PE5 | 板载 |
| 按键 | PA0(KEY_UP)、PE3(KEY1)、PE4(KEY0) | 板载，EXTI 已配但当前无回调 |

> 注意：本教程为 **Source 项目**。Front_Light 是另一块 C8T6 + CAN 的项目，等本教程走完再单独开一份。

---

## 2. 阶段路线图（由简入繁）

| 阶段 | 名称 | 这一关跑通后你将拥有 | 对应原工程文件 |
|---|---|---|---|
| S0 | 准备与环境 | 工具链就绪、自己的空工程目录、备份原工程 | CMakePresets.json、cmake/ |
| S1 | CubeMX 最小系统 + 点灯 | 72MHz 时钟、TIM1 时基、LED 闪烁、会编译烧录 | Source.ioc、main.c、stm32f1xx_hal_timebase_tim.c |
| S2 | FreeRTOS 骨架 | 三个任务并发调度、中断优先级规则落地 | Third_Party/FreeRTOS、FreeRTOSConfig.h |
| S3 | LCD 静态显示 | FSMC 驱动屏幕、显示标题与固定标签 | Core/BSP/lcd.c、Docs/LCD_Guide.md |
| S4 | DHT11 + ADC 采样 | 温湿度原始数据、电位器毫伏值 | Core/BSP/dht11.c、bsp_adc.c |
| S5 | 三任务数据管道 + UI | 完整三行读数界面、OK/E 计数、定长字符串刷新 | main.c 的 Dht11Task/LcdTask、app_shared.h |
| S6 | 串口 DMA + 空闲中断 | 环形缓冲收字节、USART1 能稳定收/发 | bsp_uart_dma.c、ring_buffer.c、stm32f1xx_it.c |
| S7 | 自定义串口协议 | 0x01 上报 / 0x02 设置 / 0x03 查询，CRC16 | custom_protocol.c、crc16.c |
| S8 | Modbus RTU 从站 | 寄存器表、功能码、异常码、单串口双协议分流 | modbus_rtu.c |
| S9 | Flash 参数掉电保存 | 周期/ID/地址掉电不丢、magic+CRC 坏块回退 | bsp_flash.c、param_storage.c |
| S10 | 低功耗 Stop + RTC 闹钟 | 采样间隔进 Stop、闹钟唤醒重建时钟、自己测电流 | bsp_lowpower.c |
| S11 | FreeRTOS 裁剪 + 安全钩子 | 堆/优先级裁剪、栈溢出与堆失败点灯停机 | FreeRTOSConfig.h、main.c 末尾钩子 |
| S12 | IAP Bootloader | BL+App 分区、串口升级、CRC 校验后搬运跳转 | Bootloader/、链接脚本、system_stm32f1xx.c |
| S13 | 整机联调与故障排查 | 按验收清单逐项打勾、故障对照表 | README 第 10/11 节 |

### 各阶段的关键点（展开时会逐条讲）

- **S1**：HSE 8MHz×9=72MHz；SysTick 让给 FreeRTOS，HAL 时基改 TIM1；按键 EXTI 优先级改 6（≥5 才不会和 RTOS 冲突）；PG9 先按推挽输出配置（DHT11 阶段再改）。
- **S2**：`heap_4`、任务栈单位是"字"（256×4=1KB）、SVC/PendSV/SysTick 不要在 `it.c` 里重定义；验证用三个任务控三盏灯/串口。
- **S3**：FSMC Bank4 / NE4(PG12)、RS=PG0(A10)、16 位、时序 AddressSetup=2 / DataSetup=4、`__HAL_AFIO_FSMCNADV_DISCONNECTED()`；**每行最多 15 字符**，超长会回绕成乱码。
- **S4**：DHT11 用 DWT 做 µs 延时，采样间隔 ≥1s；ADC1_IN1 单次软件触发、3.3V 参考、raw→mV。**ADC1/USART1/DMA 故意不放在 .ioc 里**，由 BSP 手写初始化（避免 CubeMX 重生成冲掉）。
- **S5**：`SensorData_t`、显示队列深度 1 + `xQueueOverwrite`（永远最新）、上报队列深度 5、快照 `g_latest` 单写者；`snprintf("%2d.%d C")` 保证恒 6 字符覆盖；失败显示 `--.- C` 红色。
- **S6**：DMA1_Channel5 循环接收 + IDLE 中断 → ring buffer → `ulTaskNotifyTake` 唤醒 UartTask；中断里要判断调度器是否已启动；发送仍用轮询。
- **S7**：帧 `AA | ID | CMD | LEN | DATA | CRC16L | CRC16H`，CRC 范围 ID+CMD+LEN+DATA；逐字节状态机；ID 不符/CRC 错整帧丢弃，LEN 越界重同步。
- **S8**：单串口分流——以 `0xAA` 开头进自定义协议状态机，其余字节攒够后按"10ms 静默"当 Modbus 帧；功能码 01/03/04/05/06/0F/10，异常码 01/02/03；**波特率统一 115200，不是 9600**。
- **S9**：末页 `0x0807F800`（2KB 页）存 8 字节 `PRMT+ID+周期+地址+CRC16`；先擦后写半字、回读校验；坏块用默认值 ID=1 / 2000ms / 地址 1。
- **S10**：RTC 优先 LSE(32.768kHz) 无晶振回退 LSI；设闹钟→关 ADC/USART1/DMA1/FSMC 时钟→GPIO 模拟输入→WFI；EXTI17 唤醒后第一件事 `SystemClock_Config()` 重建 72MHz；STOP 期间 SysTick/TIM1 停，`xTaskGetTickCount()` 不含睡眠时间。电流表**你自己测了填**。
- **S11**：`configUSE_TIMERS=0`、event group/stream buffer/mutex/队列集不编译、`configMAX_PRIORITIES=5`、堆 12KB→8KB、栈溢出/堆失败钩子点双 LED 停机；用 `arm-none-eabi-size` 自己填对比表。
- **S12**（最终关）：BL 32KB / App 224KB（基址 `0x08008000`）/ 备份区 `0x08040000` / 标志页 `0x08078000` / 参数页 `0x0807F800`；App 打开 `USER_VECT_TAB_ADDRESS` 偏移 `0x8000`；整包 CRC 通过才写标志；坏包不擦 App、中途掉电下次重搬。**直接调 App 时 ST-Link 仍烧到 `0x08008000`，不要整片烧到 `0x08000000` 覆盖 BL**。
- **S13**：验收清单（LCD 三行、转电位器、捂 DHT11、串口 18 字节上报、查询/设置帧、Modbus Poll 读写、断电保持）+ 故障对照表。

---

## 3. 建议的目录约定（你建工程时用）

```
D:\STM32CubeMX-6.11.1-Win\project\
├── Source\                     ← 原工程，只读对照，不要改
│   └── Docs\LEARN_教程大纲.md   ← 本文件
│   └── Docs\LEARN_教程.md       ← 我以后逐阶段追加的正文
└── Source_Study\               ← 你自己的工程目录（你来建）
    ├── (CubeMX 生成工程)
    ├── Core\BSP\               ← 你手敲：lcd/dht11/adc/uart/flash/...
    ├── Core\App\               ← 你手敲：协议和 Modbus
    └── Third_Party\FreeRTOS\   ← 你手敲/移植
```

---

## 4. 确认清单（开始 S1 前请回复确认或指出要改的地方）

1. 路线按 S0→S13 走，还是你想跳过某些阶段（比如先不做 IAP / 低功耗）？
2. 每阶段展开时，代码给到什么粒度：**完整可敲代码** / **骨架+关键函数+伪代码提示** / **只讲思路和寄存器**？
3. 你的工程目录是否就用 `Source_Study`（也可以叫别的名字）？
4. LCD 模块和 DHT11 是**带排线/已焊上拉的模块**，还是**裸屏/裸传感器需要自己焊上拉**？（影响接线描述）
5. 大纲里有没有你觉得过快或过慢的阶段？

你回复后我就写 **S0+S1 的正文**（准备 + CubeMX 最小系统 + 点灯 + 编译烧录验证），然后停下等你跑通。
