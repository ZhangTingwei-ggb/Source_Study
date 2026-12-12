# Source 项目：从零手敲学习教程（正文）

> 项目：STM32F103 数据采集与监控终端 / 正点原子精英版 V2 / STM32F103ZET6
> 约定：原工程 `Source/` **只读对照**，你自己的工程建在 `D:\STM32CubeMX-6.11.1-Win\project\Source_Study\`。
> 每次只展开一个阶段；当前已展开：**S0、S1（均已验证完成）**。
> 路线总表见 `LEARN_教程大纲.md`；S2～S13 正文见 `LEARN_教程_总索引.md` 中列出的各阶段文件。

---

# S0　准备与环境

## S0.1 你这一关要确认的硬件

- 正点原子精英版 V2（板载 STM32F103ZET6、CH340、LED、按键、电位器）
- ST-Link（SWD 四线：SWDIO / SWCK / GND / 3.3V，接板载调试排针）
- 一根 USB 线接板载 USB 口：给板子供电 + CH340 串口（S6 起要用）
- DHT11 模块（带排线，已焊上拉电阻）、2.8 寸 LCD 模块（带排线）
- **本阶段不需要接 LCD 和 DHT11**，先只做最小系统；S3/S4 再接。

> 供电二选一：ST-Link 的 3.3V 或板载 USB，不要同时怼两路。

## S0.2 在实际构建终端检查工具链

在你准备用来敲代码的 PowerShell 里逐条验证：

```powershell
arm-none-eabi-gcc --version    # Verify ARM GCC in this terminal.
ninja --version               # Verify Ninja in this terminal.
cmake --version               # CMake 3.22 or newer is required.
```

当前电脑的 STM32 扩展已经安装了 CMake、Ninja 和 ARM GCC，工具在用户目录的 `AppData/Local/stm32cube/bundles` 中。VS Code 的扩展构建可以找到它们，普通 PowerShell 若没配置 PATH 仍会提示找不到命令；这时先使用扩展提供的构建入口或把实际 `bin` 目录加入 PATH，无需重复安装。

仅在工具确实未安装时，才安装 CMake，例如：

```powershell
winget install --id Kitware.CMake
```

或去 cmake.org 下载 Windows x64 安装包，勾选 **Add CMake to the system PATH for all users**。
装完或修改 PATH 后，**关闭并重新打开 PowerShell**，再跑一次 `cmake --version`，版本至少为 3.22；4.x 也满足要求。

VS Code 装扩展：`C/C++`、`CMake Tools`、`Cortex-Debug`（后两个用于构建/调试， Cortex-Debug 本阶段不强制）。

## S0.3 建立你的工程目录

```
D:\STM32CubeMX-6.11.1-Win\project\Source_Study\    ← 你自己建，CubeMX 也生成到这里
```

**原则**：原工程 `Source/` 里的文件可以看、可以对照，但不要改它。以后每阶段我说"对照原工程 xxx 文件"，你只拿它当答案。

## S0.4 这一阶段的"编译—烧录"完整流程（先记住，S1 会跑通）

```powershell
cd D:\STM32CubeMX-6.11.1-Win\project\Source_Study
cmake --preset Debug                          # Configure build/Debug.
cmake --build --preset Debug                  # Build build/Debug/Source_Study.elf.
arm-none-eabi-objcopy -O binary build\Debug\Source_Study.elf build\Debug\firmware.bin
arm-none-eabi-size build\Debug\Source_Study.elf
```

烧录二选一：

- STM32CubeProgrammer（GUI）：ST-LINK → Connect → Open file 选 `build\Debug\Source_Study.elf` → Download。
- OpenOCD（命令行，需要先安装并把 `openocd.exe` 加 PATH）：

```powershell
openocd -f interface/stlink.cfg -f target/stm32f1x.cfg -c "program build/Debug/Source_Study.elf verify reset exit"
```

**S0 完成标准**：`cmake --version`、`ninja --version`、`arm-none-eabi-gcc --version` 三条都能出版本号，目录已建好。

---

# S1　CubeMX 最小系统 + 点灯 + 按键中断

## S1.0 这一关的目标

跑通一个"什么都没有"的最小工程：**72MHz 时钟、TIM1 当 HAL 时基、两个 LED 交替闪、三个按键能翻转 LED**。
这一关看着简单，但把后面最容易翻车的三件事全定死了：

1. **HAL 时基用 TIM1，SysTick 留给 FreeRTOS**（S2 就要用）；
2. **EXTI 中断优先级改成 6**（FreeRTOS 要求中断数值 ≥5）；
3. **GPIO 命名和电平约定**（后面 LCD 背光、DHT11 数据脚都要用）。

## S1.1 硬件怎么接

| 对象 | 接法 | 本阶段是否要动 |
|---|---|---|
| ST-Link | SWDIO / SWCK / GND / 3.3V → 板载调试排针 | **要接** |
| 板载 USB | 接 PC（供电 + CH340，S6 才用串口） | 建议接，给板子供电 |
| LED0 / LED1 | 板载 PB5 / PE5，**高电平点亮** | 不用接 |
| 按键 KEY_UP / KEY0 / KEY1 | 板载 PA0 / PE3 / PE4 | 不用接 |
| LCD 模块 | 带排线，留到 S3 | 先不插 |
| DHT11 模块 | 带排线，留到 S4 | 先不插 |

## S1.2 CubeMX 逐步配置

打开 CubeMX 6.11 → **File → New Project**：

1. **选芯片**：搜索 `STM32F103ZET6`，选 LQFP144 封装的那个，**Start Project**。
2. **Pinout & Configuration → SYS**：
   - `Debug` 选 **Serial Wire**（SWD 两线调试，别选 "No debug"，否则 ST-Link 连不上）。
   - `Timebase Source` 选 **TIM1**。**这一步是本关最关键的一步**：SysTick 必须留给 FreeRTOS，HAL 的 1ms 滴答改由 TIM1 产生。
3. **RCC**：`High Speed Clock (HSE)` 选 **Crystal/Ceramic Resonator**（精英板板载 8MHz 晶振）。
4. **Clock Configuration**：把 PLL 源选 HSE、倍频 ×9，让 SYSCLK = 72MHz；AHB 预分频 /1、APB1 /2（36MHz）、APB2 /1（72MHz）。界面上填出这几个数即可，CubeMX 会自动算。
5. **引脚配置**（直接在芯片图上点，右键 → GPIO_Output 或 EXTI）：

| 引脚 | 模式 | 上/下拉 | User Label | 说明 |
|---|---|---|---|---|
| PB5 | GPIO_Output | No pull | LED0 | 板载 LED0，高电平亮 |
| PE5 | GPIO_Output | No pull | LED1 | 板载 LED1，高电平亮 |
| PB0 | GPIO_Output | No pull | LCD_BL | LCD 背光，高电平亮（S3 用） |
| PG9 | GPIO_Output | Pull-up | DHT11_DATA | DHT11 数据脚（S4 改成输入/开漏切换） |
| PA0 | EXTI（Rising Edge） | Pull-down | KEY_UP | 板载 KEY_UP，按下为高 |
| PE3 | EXTI（Falling Edge） | Pull-up | KEY1 | 板载 KEY1，按下接地 |
| PE4 | EXTI（Falling Edge） | Pull-up | KEY0 | 板载 KEY0，按下接地 |

> User Label 一定要按表填，因为下面手写代码用的 `LED0_Pin`、`KEY_UP_Pin` 这些宏就是 CubeMX 按 label 生成的。

6. **中断优先级**：左侧 GPIO → NVIC 标签页，找到 `EXTI line0 interrupt`、`EXTI line3 interrupt`、`EXTI line4 interrupt`，把 **Preemption Priority 全改成 6**。
   > 原理：FreeRTOS 把优先级数值 ≥5 的中断划给"不受临界区管理"的那一档；如果留 0，S2 起从中断里调 `xxxFromISR` 会触发 `configASSERT` 死机。
7. **Project Manager**：
   - Project Name：`Source_Study`
   - Project Location：`D:\STM32CubeMX-6.11.1-Win\project`
   - Toolchain/IDE：选 **CMake**
   - Code Generator：保持默认（"Copy only the necessary library files"）即可。
8. 点 **GENERATE CODE**。生成完打开目录，确认有 `Core/`、`Drivers/`、`cmake/`、`CMakeLists.txt`、`STM32F103ZETx_FLASH.ld`、`startup_stm32f103xe.s`。
   其中 `Core/Src/stm32f1xx_hal_timebase_tim.c` 必须存在——它就是你刚才选 TIM1 时基生成的；没有它说明第 2 步没选对。

## S1.3 你要亲手敲的代码（完整）

> 敲法：CubeMX 生成的文件保留 HAL 驱动、启动文件、链接脚本；下面两个文件**直接整份替换成你敲的内容**。
> 不要从原工程复制粘贴——照着代码块一个字一个字敲，注释也建议敲，那是你以后回看的路标。

### 文件 1：`Core/Inc/main.h`（整份敲）

```c
#ifndef __MAIN_H
#define __MAIN_H

#ifdef __cplusplus
extern "C" {
#endif

#include "stm32f1xx_hal.h"

void Error_Handler(void);

/* S1: Pin names generated from the CubeMX user labels.
 * Keep these names consistent with the generated main.h and all callers. */
#define KEY1_Pin GPIO_PIN_3
#define KEY1_GPIO_Port GPIOE
#define KEY1_EXTI_IRQn EXTI3_IRQn
#define KEY0_Pin GPIO_PIN_4
#define KEY0_GPIO_Port GPIOE
#define KEY0_EXTI_IRQn EXTI4_IRQn
#define LED1_Pin GPIO_PIN_5
#define LED1_GPIO_Port GPIOE
#define KEY_UP_Pin GPIO_PIN_0
#define KEY_UP_GPIO_Port GPIOA
#define KEY_UP_EXTI_IRQn EXTI0_IRQn
#define LED0_Pin GPIO_PIN_5
#define LED0_GPIO_Port GPIOB
#define LCD_BL_Pin GPIO_PIN_0
#define LCD_BL_GPIO_Port GPIOB
#define DHT11_DATA_Pin GPIO_PIN_9
#define DHT11_DATA_GPIO_Port GPIOG

#ifdef __cplusplus
}
#endif

#endif /* __MAIN_H */
```

### 文件 2：`Core/Src/main.c`（整份敲）

```c
#include "main.h"

/* Private function prototypes. */
void SystemClock_Config(void);
static void MX_GPIO_Init(void);

/* --------------------------------------------------------------------------
 * S1 uses a bare-metal main loop; FreeRTOS is introduced in S2.
 * HAL_Delay() uses the 1 ms HAL tick supplied by TIM1.
 * ------------------------------------------------------------------------ */
int main(void)
{
  /* Reset peripherals and initialize HAL, including the TIM1 time base. */
  HAL_Init();

  /* System clock: HSE 8 MHz -> PLL x9 -> 72 MHz. */
  SystemClock_Config();

  /* Configure LEDs, key interrupts, backlight, and the DHT11 data pin. */
  MX_GPIO_Init();

  /* This project's LEDs are active high; RESET turns them off. */
  HAL_GPIO_WritePin(LED0_GPIO_Port, LED0_Pin, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(LED1_GPIO_Port, LED1_Pin, GPIO_PIN_RESET);

  /* Keep the backlight off until LCD initialization in S3. */
  HAL_GPIO_WritePin(LCD_BL_GPIO_Port, LCD_BL_Pin, GPIO_PIN_RESET);

  /* Idle high; S4 switches between open-drain output and released input. */
  HAL_GPIO_WritePin(DHT11_DATA_GPIO_Port, DHT11_DATA_Pin, GPIO_PIN_SET);

  for (;;)
  {
    HAL_GPIO_TogglePin(LED0_GPIO_Port, LED0_Pin);
    HAL_GPIO_TogglePin(LED1_GPIO_Port, LED1_Pin);
    HAL_Delay(500U);
  }
}

/* --------------------------------------------------------------------------
 * Configure the system clock tree.
 * SYSCLK=72MHz, HCLK=72MHz, PCLK1=36MHz, PCLK2=72MHz.
 * ------------------------------------------------------------------------ */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_ON;
  RCC_OscInitStruct.HSEPredivValue = RCC_HSE_PREDIV_DIV1;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLMUL = RCC_PLL_MUL9;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK   | RCC_CLOCKTYPE_SYSCLK |
                               RCC_CLOCKTYPE_PCLK1  | RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV2;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_2) != HAL_OK)
  {
    Error_Handler();
  }
}

/* --------------------------------------------------------------------------
 * Set initial output levels, configure pins, then enable EXTI at priority 6.
 * ------------------------------------------------------------------------ */
static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};

  __HAL_RCC_GPIOE_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();
  __HAL_RCC_GPIOG_CLK_ENABLE();

  /* Initial levels: LEDs off, backlight off, DHT11 bus idle high. */
  HAL_GPIO_WritePin(LED1_GPIO_Port, LED1_Pin, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(LCD_BL_GPIO_Port, LCD_BL_Pin, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(LED0_GPIO_Port, LED0_Pin, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(DHT11_DATA_GPIO_Port, DHT11_DATA_Pin, GPIO_PIN_SET);

  /* PE3 / PE4: falling-edge key inputs with internal pull-ups. */
  GPIO_InitStruct.Pin  = KEY1_Pin | KEY0_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_IT_FALLING;
  GPIO_InitStruct.Pull = GPIO_PULLUP;
  HAL_GPIO_Init(GPIOE, &GPIO_InitStruct);

  /* PE5: LED1 push-pull output. */
  GPIO_InitStruct.Pin   = LED1_Pin;
  GPIO_InitStruct.Mode  = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull  = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(LED1_GPIO_Port, &GPIO_InitStruct);

  /* PA0: rising-edge KEY_UP input with an internal pull-down. */
  GPIO_InitStruct.Pin  = KEY_UP_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_IT_RISING;
  GPIO_InitStruct.Pull = GPIO_PULLDOWN;
  HAL_GPIO_Init(KEY_UP_GPIO_Port, &GPIO_InitStruct);

  /* PB0 backlight and PB5 LED0: push-pull outputs. */
  GPIO_InitStruct.Pin   = LCD_BL_Pin | LED0_Pin;
  GPIO_InitStruct.Mode  = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull  = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /* PG9: ordinary output here; the S4 driver changes its mode at runtime. */
  GPIO_InitStruct.Pin   = DHT11_DATA_Pin;
  GPIO_InitStruct.Mode  = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull  = GPIO_PULLUP;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(DHT11_DATA_GPIO_Port, &GPIO_InitStruct);

  /* Enable all three key interrupts at logical priority 6. */
  HAL_NVIC_SetPriority(EXTI0_IRQn, 6, 0);
  HAL_NVIC_EnableIRQ(EXTI0_IRQn);
  HAL_NVIC_SetPriority(EXTI3_IRQn, 6, 0);
  HAL_NVIC_EnableIRQ(EXTI3_IRQn);
  HAL_NVIC_SetPriority(EXTI4_IRQn, 6, 0);
  HAL_NVIC_EnableIRQ(EXTI4_IRQn);
}

/* --------------------------------------------------------------------------
 * Called through the HAL from EXTI0/3/4_IRQHandler in stm32f1xx_it.c.
 * This initial exercise toggles LEDs without debouncing.
 * ------------------------------------------------------------------------ */
void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
  if (GPIO_Pin == KEY_UP_Pin)
  {
    HAL_GPIO_TogglePin(LED0_GPIO_Port, LED0_Pin);
  }
  else if ((GPIO_Pin == KEY0_Pin) || (GPIO_Pin == KEY1_Pin))
  {
    HAL_GPIO_TogglePin(LED1_GPIO_Port, LED1_Pin);
  }
}

/* --------------------------------------------------------------------------
 * TIM1 supplies the 1 ms HAL tick; retain this callback.
 * SysTick is reserved for FreeRTOS from S2 onward.
 * ------------------------------------------------------------------------ */
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
  if (htim->Instance == TIM1)
  {
    HAL_IncTick();
  }
}

/* Disable interrupts and halt so the debugger can inspect the failure. */
void Error_Handler(void)
{
  __disable_irq();
  while (1)
  {
  }
}
```

> `stm32f1xx_it.c` 里 CubeMX 已经生成好 `EXTI0_IRQHandler` / `EXTI3_IRQHandler` / `EXTI4_IRQHandler` / `TIM1_UP_IRQHandler` 并调用 HAL 的中断入口，**这个文件本阶段不用你敲**。只要确认里面有 `HAL_GPIO_EXTI_IRQHandler(KEY_UP_Pin)`（或 `GPIO_PIN_0`）之类的调用即可。

## S1.4 构建脚本（完整可敲）

### 文件 3：`CMakePresets.json`（工程根目录，整份敲）

```json
{
    "version": 3,
    "configurePresets": [
        {
            "name": "default",
            "hidden": true,
            "generator": "Ninja",
            "binaryDir": "${sourceDir}/build/${presetName}",
            "toolchainFile": "${sourceDir}/cmake/gcc-arm-none-eabi.cmake",
            "cacheVariables": {
                "CMAKE_EXPORT_COMPILE_COMMANDS": "ON"
            }
        },
        {
            "name": "Debug",
            "inherits": "default",
            "cacheVariables": {
                "CMAKE_BUILD_TYPE": "Debug"
            }
        },
        {
            "name": "RelWithDebInfo",
            "inherits": "default",
            "cacheVariables": {
                "CMAKE_BUILD_TYPE": "RelWithDebInfo"
            }
        },
        {
            "name": "Release",
            "inherits": "default",
            "cacheVariables": {
                "CMAKE_BUILD_TYPE": "Release"
            }
        },
        {
            "name": "MinSizeRel",
            "inherits": "default",
            "cacheVariables": {
                "CMAKE_BUILD_TYPE": "MinSizeRel"
            }
        }
    ],
    "buildPresets": [
        {
            "name": "Debug",
            "configurePreset": "Debug"
        },
        {
            "name": "RelWithDebInfo",
            "configurePreset": "RelWithDebInfo"
        },
        {
            "name": "Release",
            "configurePreset": "Release"
        },
        {
            "name": "MinSizeRel",
            "configurePreset": "MinSizeRel"
        }
    ]
}
```

### 文件 4：`CMakeLists.txt`（工程根目录，整份敲）

CubeMX 会生成一份带完整注释的版本；本阶段直接替换成下面这份精简版。
后面每阶段我都会给你"往这里追加哪几行"，你照着加，就能理解构建是怎么随工程长大的。

```cmake
cmake_minimum_required(VERSION 3.22)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Debug")
endif()

set(CMAKE_PROJECT_NAME Source_Study)

# CubeMX toolchain: ARM GCC, Cortex-M3, and the linker script.
include("cmake/gcc-arm-none-eabi.cmake")

set(CMAKE_EXPORT_COMPILE_COMMANDS TRUE)

project(${CMAKE_PROJECT_NAME} LANGUAGES C ASM)
message("Build type: " ${CMAKE_BUILD_TYPE})

add_executable(${CMAKE_PROJECT_NAME})

# CubeMX supplies HAL, CMSIS, startup, and main.c through an INTERFACE target.
add_subdirectory(cmake/stm32cubemx)

# Add project-owned sources here in later stages.

target_link_libraries(${CMAKE_PROJECT_NAME}
    stm32cubemx
)
```

> `cmake/gcc-arm-none-eabi.cmake` 和 `cmake/stm32cubemx/CMakeLists.txt` 由 CubeMX 生成，**不用敲**。
> 但要打开 `cmake/gcc-arm-none-eabi.cmake` 看一眼第 42 行：链接脚本名必须和你目录下的 `.ld` 文件一致（`STM32F103ZETx_FLASH.ld`）。不一致就改这一行。

## S1.5 编译、烧录

```powershell
cd D:\STM32CubeMX-6.11.1-Win\project\Source_Study
cmake --preset Debug
cmake --build --preset Debug
arm-none-eabi-size build\Debug\Source_Study.elf
arm-none-eabi-objcopy -O binary build\Debug\Source_Study.elf build\Debug\firmware.bin
```

- 编译成功标志：出现 `Linking C executable Source_Study.elf` 和 `--print-memory-usage` 的 Flash/RAM 占用表。
- 烧录：STM32CubeProgrammer 选 `build\Debug\Source_Study.elf` 下载；或按 S0.4 的 OpenOCD 命令。
- 想生成带符号调试：`arm-none-eabi-objdump -h build\Debug\Source_Study.elf` 可以看段分布。

## S1.6 验证清单（全部打勾才进 S2）

- [ ] 上电后 LED0、LED1 **交替闪烁**（各亮 500ms）。
- [ ] 按 KEY_UP，LED0 状态翻转（不受 500ms 自动翻转干扰时看得出来）。
- [ ] 按 KEY0 或 KEY1，LED1 状态翻转。
- [ ] `Core/Src/stm32f1xx_hal_timebase_tim.c` 存在，`HAL_Delay(500)` 确实不卡死。
- [ ] `cmake --build --preset Debug` 零错误，能生成 `.elf` 和 `.bin`。
- [ ] 在 `main.c` 的 `MX_GPIO_Init()` 里，三个 EXTI 优先级都是 **6**。

## S1.7 常见坑（先看这里，再翻原工程）

| 现象 | 原因 / 处理 |
|---|---|
| 程序卡在 `HAL_Delay()`，LED 不闪 | Timebase Source 没选 TIM1，`HAL_InitTick` 用 SysTick 但初始化异常；回 CubeMX 第 2 步重选 TIM1，确认 `stm32f1xx_hal_timebase_tim.c` 已生成 |
| 编译报 `undefined reference to HAL_InitTick` | 同上，timebase 文件没进构建；检查 `cmake/stm32cubemx/CMakeLists.txt` 里有没有 `stm32f1xx_hal_timebase_tim.c` |
| ST-Link 连不上 | SYS → Debug 选了 "No debug"；改成 Serial Wire 重新生成 |
| 按键完全没反应 | EXTI 模式/上下拉和表不一致（KEY_UP 上升沿+下拉，KEY0/1 下降沿+上拉）；或 label 没填导致宏不匹配 |
| 按键有反应但 S2 后一按就死 | EXTI 优先级留了 0；本阶段就改成 6，别等 FreeRTOS 起来再改 |
| LED 亮灭和代码预期相反 | 你的板子 LED 极性若与精英板 V2 不同，把 `GPIO_PIN_SET`/`RESET` 对调；原工程按"SET=亮"设计（Modbus 线圈读回和错误钩子都是 SET=亮） |
| `cmake : 无法将项识别为 cmdlet` | CMake 没装或没进 PATH；装完重开终端 |
| 链接报找不到 `STM32F103ZETx_FLASH.ld` | 工具链文件里的脚本名和实际 `.ld` 文件名不一致 |

## S1.8 这一关你真正学到的东西

1. **时钟树**：HSE 8MHz ×9 = 72MHz，APB1 36MHz / APB2 72MHz；HAL 的 1ms 滴答可以来自任意定时器。
2. **SysTick 让位**：FreeRTOS 要独占 SysTick，所以 HAL 时基必须挪到 TIM1——这是整个 Source 工程能跑 RTOS 的前提。
3. **中断优先级分层**：`configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY` 对应的概念在这里落地：数值 ≥5 的中断才允许调用 FreeRTOS 的 `FromISR` API。
4. **CubeMX 与手写的边界**：HAL/GPIO 初始化交给生成，业务逻辑放进自己的 `main.c`；后面所有 BSP 都遵循这个边界。

**阶段完成判定**：S1.6 全部打勾 → 回复"下一步"，我展开 **S2：FreeRTOS 骨架（三个任务并发 + 中断优先级验证 + heap_4 移植）**。
