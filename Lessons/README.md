# 全阶段完整示例

这里保存 S5～S12 的完整手写文件，源码注释统一英文，配套原理和操作在 [中文教程总索引](../Docs/LEARN_教程_总索引.md)。当前 `Core` 是你学到的 S4 固件，示例不会自动启用。

## 文件怎么使用

| 阶段 | 新文件/替换 | 延续内容 |
|---|---|---|
| S5 | `app.c`、`app_shared.h`、`uart_task.c` → `Core/App` | S4 两种传感器和 LCD 驱动 |
| S6 | ring/UART → `Core/BSP`，替换 `Core/App/uart_task.c` | S5 app与共享头 |
| S7 | CRC/内存参数 → `Core/BSP`，协议 → `Core/App`，替换UART任务 | S6 驱动 |
| S8 | Modbus → `Core/App`，替换UART任务 | S7 参数头及RAM实现 |
| S9 | Flash → `Core/BSP`，替换同目录参数实现 | S7 `param_storage.h`不变 |
| S10 | 低功耗模块 → `Core/BSP`，在启动任务前做独立实验 | 正常采样任务仍用延时 |
| S11 | 测量与核对现有配置 | 不新增一份内核/任务实现 |
| S12 | 独立Bootloader的`main.c`、`bl_config.h`与PC工具 | App按分区和IRQ要求修改 |
| S13 | 验收与实测记录 | 按全套限制验收 |

同名实现是“替换”，不能把 S5/S6/S7/S8 四份 UART 任务一起编译，也不能把 RAM 和 Flash 参数实现一起编译。

## S5 开始怎样接入 main.c

当前 S4 在 `main.c` 里实现三个任务。学习到 S5 时：

1. `USER CODE BEGIN Includes` 引入 `FreeRTOS.h`、`task.h`、`app_shared.h`。
2. 清理旧S4的用户类型、宏、调试变量、任务原型和用户区0里的任务/绘制定义；保留生成代码。
3. `USER CODE BEGIN 2` 用 `App_Start();` 替换旧ADC初始化、任务创建和调度器启动段。
4. 保留时钟、GPIO、FSMC、错误处理、HAL回调和两个FreeRTOS钩子；它们不是要删除的旧任务。
5. 将新应用文件加入CMake，`Core/App`加入头文件目录，设置一个`STUDY_STAGE`。

阶段宏从5逐步改到当前阶段。共享`app.c`中只有已经学过的模块在对应阶段参与编译。S10受控实验的三行调用见对应教程；S12还需App入口显式`__enable_irq()`。

## 构建全部示例

先在已配置STM32工具的终端构建当前根工程，再运行：

```powershell
cmake --build --preset Debug
py Tests/build_lessons.py
```

脚本读取实际`compile_commands.json`，使用相同ARM GCC、HAL、CMSIS、FreeRTOS和生成硬件配置。它在`build/Lessons`生成阶段入口与中断文件，不修改`Core`，对手写示例启用`-Werror`，分别链接：

| 输出 | 基址/长度 |
|---|---|
| `S5`～`S8` ELF | `0x08000000` / 512KB |
| `S9`～`S11` ELF | `0x08000000` / 510KB，保留参数页 |
| `S12/Source_Study_S12.elf` | `0x08008000` / 224KB |
| `Bootloader/Bootloader_Study.elf` | `0x08000000` / 32KB |

只检查某阶段可加`--stages 8 9`。编译缓存包含编译器参数、源文件和头文件摘要；改接口后会重新编译。当前链接脚本的RWX段警告单独保留，不掩盖其他链接警告。

这些产物用于审查示例和学习构建关系。实际接入自己的工程仍需阅读对应阶段、检查接线并按验证清单烧录。S4的ELF不能与偏移App/Bootloader混用。

## 规范与验证

应用函数统一`App_`，驱动按`BSP_UART_`/`BSP_Flash_`/`DHT11_`/`LCD_`等模块前缀，协议使用`CProto_`/`Modbus_`/`CRC16_`/`Param_`，Bootloader使用`BL_`。HAL/FreeRTOS规定回调不改名；指针参数`p_`、文件私有变量`s_`、单位后缀`_ms/_us/_mv`。

代码与中文说明通过[教程审计](../Tests/audit_tutorials.py)检查注释、链接和旧命名；[回归验证说明](../Tests/README.md)区分构建、模拟器测试与板上实测。
