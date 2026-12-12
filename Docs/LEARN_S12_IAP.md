# S12：先验证新镜像，再安装和跳转

> 前置：S9 参数格式、S11 资源和错误处理已理解。目标：分清 Bootloader 与 App 的构建边界，完成接收、验证、安装、启动四步。
> 本章提供新的完整英文注释示例，不再要求和参考工程逐字相同。真实 Flash 写入和断电恢复必须在板上验证。

## 1. 两个程序，两份启动入口

Bootloader 不运行 FreeRTOS，使用 SysTick 作为 HAL 时基；App 保留 FreeRTOS 和 TIM1。两个程序分别生成 ELF，不能把两个 `main.c` 链接在一个目标里。

| 区域 | 起点 | 大小 | 谁使用 |
|---|---|---|---|
| Bootloader | `0x08000000` | 32KB | 固定引导程序 |
| App | `0x08008000` | 224KB | 实际运行的应用 |
| Download | `0x08040000` | 224KB | 新镜像暂存 |
| 状态页 | `0x08078000` | 2KB | NORMAL/PENDING、长度、CRC |
| 保留区 | `0x08078800` | 28KB | 当前不用 |
| 参数页 | `0x0807F800` | 2KB | S9 参数，Bootloader 不写 |

Bootloader 运行时只允许擦写 App、Download、状态页，绝不擦自己的引导区或参数页。START/DATA 仅操作 Download；只有完整镜像和向量验证通过、PENDING 状态保存成功后，才安排安装 App。

## 2. 完整文件与构建

| 完整示例 | 用途 |
|---|---|
| [bl_config.h](../Lessons/S12/bl_config.h) | 地址、协议、固定状态记录布局 |
| [main.c](../Lessons/S12/main.c) | 完整 Bootloader，包含轮询 UART 与 SysTick |
| [fw_update.py](../Lessons/S12/fw_update.py) | 配套 PC 工具，支持无串口 dry-run |

### 先改 App 的链接地址和 VTOR

App 的链接脚本 FLASH 区改为：

```ld
FLASH (rx) : ORIGIN = 0x08008000, LENGTH = 224K
```

App 的 `system_stm32f1xx.c` 打开向量重定位，FLASH 分支偏移改为：

```c
#define USER_VECT_TAB_ADDRESS
/* In the FLASH branch of the vector-table configuration. */
#define VECT_TAB_BASE_ADDRESS FLASH_BASE
#define VECT_TAB_OFFSET       0x00008000U
```

这些宏修改现有定义，不是在文件末尾再定义一遍。Bootloader 的 `system_stm32f1xx.c` 保持偏移 0。

**App 还需显式恢复中断。** 本章跳转保持 PRIMASK=1，避免向量表和栈切换期间执行旧中断；`HAL_Init()` 和 `SystemInit()` 不承诺替你清 PRIMASK。在 App 的 `main()`、`USER CODE BEGIN 1` 加：

```c
/* VTOR and C runtime initialization have completed before main entry. */
__enable_irq();
```

此时启动代码已初始化 C 运行环境，`SystemInit()` 已设置 App 的 VTOR。随后正常运行 HAL、时钟配置和 `App_Start()`。

### 建 Bootloader 工程

可单独建立 `Bootloader_Study` 目录，复用同一型号的 HAL/CMSIS、startup、system、syscalls、sysmem 和工具链；链接脚本 FLASH 长度为 32K、起点 `0x08000000`。将本章 `main.c` 和 `bl_config.h` 放入 `Core/Src`、`Core/Inc`。

本例自己提供 `HAL_UART_MspInit()`、`SysTick_Handler()` 和错误处理，因此不要同时编译 CubeMX 生成的另一份 UART MSP、同名 ISR 和 `main.c`。不加入 FreeRTOS、TIM1 HAL 时基、LCD 或 App 模块。CMake 选择如下输入即可：

```cmake
target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    Core/Src/main.c
    Core/Src/system_stm32f1xx.c
    Core/Src/syscalls.c
    Core/Src/sysmem.c
    startup_stm32f103xe.s
    Drivers/STM32F1xx_HAL_Driver/Src/stm32f1xx_hal.c
    Drivers/STM32F1xx_HAL_Driver/Src/stm32f1xx_hal_cortex.c
    Drivers/STM32F1xx_HAL_Driver/Src/stm32f1xx_hal_rcc.c
    Drivers/STM32F1xx_HAL_Driver/Src/stm32f1xx_hal_rcc_ex.c
    Drivers/STM32F1xx_HAL_Driver/Src/stm32f1xx_hal_gpio.c
    Drivers/STM32F1xx_HAL_Driver/Src/stm32f1xx_hal_flash.c
    Drivers/STM32F1xx_HAL_Driver/Src/stm32f1xx_hal_flash_ex.c
    Drivers/STM32F1xx_HAL_Driver/Src/stm32f1xx_hal_uart.c
)
target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE
    USE_HAL_DRIVER STM32F103xE HAL_UART_MODULE_ENABLED
)
```

这是 Bootloader 的独立源文件清单，不与已经列入同一文件的 `stm32cubemx` INTERFACE 源表重复相加。相同 `.c` 必须只编译一次。目录、include、链接脚本按本地实际路径配置。

仓库提供 [build_lessons.py](../Tests/build_lessons.py) 自动构建检查，可在当前 S4 Debug 构建后生成各阶段示例，包括独立 Bootloader 和偏移后的 App；详见 [示例说明](../Lessons/README.md)。它只在 `build/Lessons` 生成产物，不改当前根工程的 Flash 基址。

## 3. 四步升级流程

```mermaid
flowchart TD
    A[START: validate size, erase Download] --> B[DATA: sequence and bounds, program Download]
    B --> C[END: full CRC and vector checks]
    C -->|valid| D[Save and verify PENDING]
    D --> E[ACK, reset]
    E --> F[Boot: verify Download again]
    F --> G[Erase App, copy, verify App]
    G --> H[Save and verify NORMAL]
    H --> I[Validate vectors, clear old IRQ state, jump]
    C -->|invalid| J[NACK, keep App contents]
```

START 不把尚未验证的长度和 CRC 当成新的持久 App 描述，旧 NORMAL 记录在下载期间保持。传输中断时，旧 App 仍可按旧描述验证。

PENDING 在整个搬运期间保持。复制中断后，下次复位只有在 Download 仍有效时才重新复制；复制失败或 App 验证失败不跳可疑镜像。

## 4. 按函数读代码

| 函数 | 输入/输出 | 学习重点 |
|---|---|---|
| `BL_IsWritable()` | 地址、长度→允许/拒绝 | 用减法比较剩余范围，避免地址加法溢出 |
| `BL_ErasePages()` / `BL_ProgramBytes()` | 合法区域→擦写状态 | 页对齐、半字对齐、32 位长度、解锁/上锁 |
| `BL_LoadRecord()` / `BL_SaveRecord()` | 16 字节状态记录 | 编译期确认布局，CRC 只算前 12 字节 |
| `BL_HasValidVectors()` | 镜像前 8 字节 | MSP 在 64KB SRAM、8 字节对齐，复位入口为 Thumb 且在 App 镜像内 |
| `BL_VerifyImage()` | 镜像地址、长度、CRC→验证状态 | 大小、向量和整包 CRC 都通过 |
| `BL_InstallPendingImage()` | 持久 PENDING→NORMAL | 重验备份再擦 App，回读 App 后才写 NORMAL |
| `BL_ProcessFrame()` | 一帧→响应及状态变化 | 合法长度、CRC、seq、remaining size |
| `BL_TryJumpToApp()` | 已验证 NORMAL→App | 清旧中断、VTOR、MSP、非返回分支 |

`BL_BranchToApp()` 用 GCC naked 汇编只做设置 MSP 和 `bx`。不能在普通 C 函数里先换 MSP，再继续使用该函数原来的栈帧、局部变量或返回序列。

本例没有后台中断接收，PC 必须一包一包等待 ACK：写 Flash 期间不继续灌入数据，因此轮询接收可清楚展示状态机，又避免掩盖 Flash 阻塞与接收溢出的关系。

CRC 仅检测差错，不能拒绝攻击者构造的合法 CRC 镜像。正式安全升级还需要签名验证、可信根和防回滚设计，不能把本实验称为安全启动。

## 5. 串口协议

```text
AA | CMD | LEN | DATA | CRC_LO | CRC_HI
CRC covers CMD + LEN + DATA.
```

| 命令 | DATA | 结果 |
|---|---|---|
| 10 START | size u32 LE + image CRC u16 LE | 成功擦 Download 后 ACK |
| 11 DATA | seq u16 LE + 最多128字节、偶数长度数据 | 每包验证顺序与边界，写完 ACK |
| 12 END | 无 | 整包验证、PENDING 保存成功，ACK 后复位 |
| 13 QUERY | 无 | 93 状态帧：state/size/CRC/App CRC/Bootloader version |
| 14 JUMP | 无 | 仅已验证 NORMAL App 能启动 |

ACK 命令 90、NACK 命令 9F，数据 00 成功、01 失败。Bootloader 的帧格式没有设备 ID 字段，与 S7 的应用协议不是同一帧布局。

QUERY 版本是 Bootloader 的 `BL_VERSION`，不自动等于 App 版本。示例没有逐镜像版本元数据，不能用它验证“新 App 的版本更新”。

## 6. 先 dry-run，再真实传输

将 App ELF 转为 bin，确认 `.isr_vector` 为 `0x08008000`：

```powershell
arm-none-eabi-objdump -h build/Debug/Source_Study.elf
arm-none-eabi-objcopy -O binary build/Debug/Source_Study.elf build/Debug/app.bin
py Lessons/S12/fw_update.py --file build/Debug/app.bin --dry-run
```

dry-run 只读文件和计算协议，不需要 pyserial 或连接硬件。真实传输安装依赖后，复位板子，在 3 秒命令窗口内运行：

```powershell
py -m pip install pyserial
py Lessons/S12/fw_update.py --port COM3 --file build/Debug/app.bin
```

COM3 换成实际端口。奇数镜像最后补 FF 后再计算 CRC，Bootloader 按相同的偶数长度安装。

第一次只烧 Bootloader，状态为空时留在命令模式；然后用配套工具传 App，产生有效 NORMAL 记录。若直接用 ST-Link 烧 App，还需要建立与这个镜像匹配的状态记录；本例不在“向量看起来合法但无完整描述”的情况下自动跳转。

## 7. 断电保证的准确边界

状态页是单页擦写，若写 PENDING 或 NORMAL 时掉电，记录本身可能损坏。Bootloader 会留在恢复模式，允许重新下载；**不能保证所有断电时刻都自动启动旧 App 或新 App**。

具体分开测：

| 断电点 | 本例应有行为 |
|---|---|
| 仅收了一部分 DATA | 未擦 App；旧 NORMAL 记录仍有效时可启动旧 App |
| 完整 PENDING 已保存，正在复制 App | 下次重验 Download 后重装 |
| 状态页擦写过程中 | 记录可能无效，留在 Bootloader 重新下载 |
| Download 校验错误 | 不进入新的 App 擦除流程 |

要覆盖状态页写入窗口，需要双记录/双页、序号和提交协议，这是进一步设计，不用“CRC 总会自愈”代替。

## 8. 验证

- [ ] Bootloader ELF 不超过 32KB，App 不超过224KB，各自向量表地址正确。
- [ ] 配套工具查询、START、顺序 DATA、END 全部通过；首次安装后 App 运行。
- [ ] 检查 `SCB->VTOR`、App PRIMASK、SysTick 和按键中断。
- [ ] 错 CRC、乱序、超大长度不越界写；不把坏 Download 搬入 App。
- [ ] 将镜像指向错误复位入口时，END 被拒绝。
- [ ] 分别在下载中、搬运中、状态写入中测试断电，记录实际恢复方式。
- [ ] 参数页和 Bootloader 区内容不被擦写。

烧录 ELF 使用其链接地址；不要把 App bin 按 `0x08000000` 下载。完成后进入 [S13](LEARN_S13_联调排查.md)，按功能与限制一起验收。
