# Source_Study：全套中文教程

当前学习到 **S4**。全部阶段采用中文教学、英文代码注释和统一模块命名，先看[学习方法与规范](LEARN_S1-S4_学习路线.md)，再按顺序推进。[完整后续示例](../Lessons/README.md)保存可手写的文件；当前`Core`仍为S4，不会因教程更新直接变成最终应用。

| 阶段 | 主题 | 教程 | 主要结果 |
|---|---|---|---|
| S0/S1 | 环境、时钟、点灯、按键 | [S1](LEARN_S1_KEY.md) | 能构建和烧录 |
| S2 | FreeRTOS三任务 | [S2](LEARN_S2_FreeRTOS.md) | 理解调度与阻塞 |
| S3 | LCD/FSMC | [S3](LEARN_S3_LCD.md) | 固定页面 |
| S4 | DHT11和ADC | [S4](LEARN_S4_传感器.md) | 当前阶段，观察状态与读数 |
| S5 | 队列与实时显示 | [S5](LEARN_S5_三任务.md) | 样本传递、完整快照 |
| S6 | UART DMA | [S6](LEARN_S6_串口DMA.md) | HT/TC/IDLE和回显 |
| S7 | 自定义协议 | [S7](LEARN_S7_自定义协议.md) | CRC、查询、RAM参数 |
| S8 | Modbus | [S8](LEARN_S8_Modbus.md) | 寄存器、异常、广播 |
| S9 | Flash参数 | [S9](LEARN_S9_Flash参数.md) | 明确格式与回读验证 |
| S10 | Stop实验 | [S10](LEARN_S10_低功耗.md) | 调度前受控唤醒与恢复 |
| S11 | 资源测量 | [S11](LEARN_S11_裁剪.md) | 堆、栈、链接结果 |
| S12 | IAP | [S12](LEARN_S12_IAP.md) | 独立BL、验证后安装 |
| S13 | 联调 | [S13](LEARN_S13_联调排查.md) | 功能与限制一起验收 |

## 统一约定

- 应用任务是`App_SensorTask`、`App_LcdTask`、`App_UartTask`；库规定回调保留原名。
- S7先使用RAM参数，S9再替换为Flash，同名实现只编译一份。
- 周期统一1000～60000ms；USART1统一115200-8N1；共享端口实验保留Modbus地址170。
- S8默认关闭主动自定义上报；10ms软件判帧用于本课程PC实验，严格RTU需要更精确边界。
- S10先做调度前受控Stop，不直接在采样任务关闭其他任务的外设。
- S12按Bootloader与App分别构建，明确状态页擦写时掉电可能进入恢复模式。
- 自己填写功耗、栈余量、吞吐和断电测试结果。构建通过与模拟回归不等于板上已验证。

辅助阅读：[LCD逐函数说明](LCD_Guide.md)、[模块接口表](Backend_Modules.md)、[构建与回归验证](../Tests/README.md)。`Source`与`Front_Light`保留作为参考项目。
