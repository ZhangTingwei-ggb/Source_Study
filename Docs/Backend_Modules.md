# 模块与阶段接口速查

本表对应当前统一后的课程。当前`Core`学习固件为S4，后续完整手写文件在[Lessons](../Lessons/README.md)，不把参考工程的历史验证记录当作本工程实测结果。

| 模块 | 文件/入口 | 引入阶段 | 主要约定 |
|---|---|---|---|
| 温湿度 | `DHT11_Init/Read` | S4 | 单任务、微秒时序、失败保持调用方数据 |
| 电位器 | `BSP_ADC_Init/TryReadRaw/ToMillivolt` | S4 | 初始化在前，数据与状态分开 |
| 显示 | `LCD_Init/Clear/ShowString` | S3 | FSMC在前，单显示任务访问 |
| 应用管道 | `App_Start/GetLatestSample` | S5 | 两队列、同一保护下复制快照 |
| UART | `BSP_UART_Init/ReadBytes/Send/IRQHandler` | S6 | HT/TC/IDLE、单发送者、丢失计数 |
| 环形缓冲 | `RingBuffer_Init/Write/Read` | S6 | 单生产者/消费者，511可用槽 |
| 参数 | `Param_Load/GetConfig/SetConfig` | S7/S9 | 先RAM，再换Flash；整组验证 |
| 自定义协议 | `CProto_BuildFrame/ParseByte` | S7 | AA头、长度、CRC与命令校验 |
| Modbus | `Modbus_Process` | S8 | 完整请求、明确异常和广播 |
| 参数页 | `BSP_Flash_*` | S9 | 固定10字节记录、写后回读 |
| Stop实验 | `BSP_LP_Init/EnterStopSec` | S10 | 调度前受控实验，非tickless实现 |
| 引导程序 | `BL_*` | S12 | 独立工程、先验证再安装、明确掉电边界 |

USART1统一115200-8N1。S8默认Modbus模式不主动发送自定义上报；共享模式是有帧间隔和保留地址的实验，不能声称等价于严格RTU时序。

周期统一1000～60000ms，默认2000；ID为1～254，Modbus地址1～247，本课程保留170。参数页在`0x0807F800`，普通S9固件链接510KB；IAP App在`0x08008000`，224KB。

构建验证、模拟回归和板上测试分别见[Tests说明](../Tests/README.md)与[S13验收](LEARN_S13_联调排查.md)。
