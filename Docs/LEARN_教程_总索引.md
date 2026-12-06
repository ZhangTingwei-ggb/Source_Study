# Source 项目手敲教程 · 总索引

> 你的工程：`D:\STM32CubeMX-6.11.1-Win\project\Source_Study\`
> 原工程（只读对照）：`D:\STM32CubeMX-6.11.1-Win\project\Source\`
> 开发环境：STM32CubeMX 6.11 + VS Code + CMake/Ninja + ARM GCC

## 阅读顺序

| 阶段 | 主题 | 文档 | 状态 |
|---|---|---|---|
| S0+S1 | 环境准备、CubeMX 最小系统、点灯与按键、调试配置 | [LEARN_教程.md](LEARN_教程.md) | **已完成并验证**（ST-Link 直插电脑 USB 口；F5 后需再按一次 F5 继续运行） |
| S2 | FreeRTOS 移植与三任务骨架 | [LEARN_S2_FreeRTOS.md](LEARN_S2_FreeRTOS.md) | 教程正文 |
| S3 | LCD / FSMC 静态显示 | [LEARN_S3_LCD.md](LEARN_S3_LCD.md) | 教程正文 |
| S4 | DHT11 + ADC 采样 | [LEARN_S4_传感器.md](LEARN_S4_传感器.md) | 教程正文 |
| S5 | 三任务数据管道与 UI | [LEARN_S5_三任务.md](LEARN_S5_三任务.md) | 教程正文 |
| S6 | 串口 DMA + 空闲中断 + 环形缓冲 | [LEARN_S6_串口DMA.md](LEARN_S6_串口DMA.md) | 教程正文 |
| S7 | 自定义串口协议 + CRC16 | [LEARN_S7_自定义协议.md](LEARN_S7_自定义协议.md) | 教程正文 |
| S8 | Modbus RTU 从站 | [LEARN_S8_Modbus.md](LEARN_S8_Modbus.md) | 教程正文 |
| S9 | Flash 参数掉电保存 | [LEARN_S9_Flash参数.md](LEARN_S9_Flash参数.md) | 教程正文 |
| S10 | 低功耗 Stop + RTC 闹钟 | [LEARN_S10_低功耗.md](LEARN_S10_低功耗.md) | 教程正文 |
| S11 | FreeRTOS 裁剪 + 安全钩子 | [LEARN_S11_裁剪.md](LEARN_S11_裁剪.md) | 教程正文 |
| S12 | IAP Bootloader + App 分区升级 | [LEARN_S12_IAP.md](LEARN_S12_IAP.md) | 教程正文 |
| S13 | 整机联调与故障排查 | [LEARN_S13_联调排查.md](LEARN_S13_联调排查.md) | 教程正文 |

## 约定

0. **S7 的小例外**：原工程协议代码依赖 S9 的 `Param_*` 接口，所以做 S7 时要先按 S7 文档开头提示，把 S9 的 `bsp_flash.c/h` 与 `param_storage.c/h` 四个文件一起敲进去（原理留在 S9 讲）。另外 S9 原工程有一处结构体/CRC 瑕疵，文档里给了必须落实的三行修正，否则参数无法掉电保持。
1. 每份文档开头写明依赖阶段；**必须跑通前一阶段的验证清单再往下做**。
2. 逻辑代码要求整份手敲；FreeRTOS 内核源码、`lcdfont.h` 字库表、链接脚本等属于发行版/数据文件，文档里明确写"复制，不手敲"。
3. 原工程 `Source/` 只作对照答案，不要改动。
4. 每阶段都要往根 `CMakeLists.txt` 追加对应源文件；文档里给出精确行。
5. 调试注意：ST-Link 直插电脑 USB 口（扩展坞 Type-C 口不通）；F5 下载后会停在 `main`，需**再按一次 F5** 才运行。

## 另一个项目

Front_Light（车载前大灯 CAN 控制系统，STM32F103C8T6）尚未写教程。等 Source 全部完成后，可另开一份 `Front_Light/Docs/LEARN_...` 文档。
