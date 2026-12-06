# S12　IAP Bootloader + App 双区升级（全程最难一关）

> 项目：STM32F103 数据采集与监控终端 / 正点原子精英版 V2 / STM32F103ZET6
> 约定：原工程 `Source/` 只读对照，你自己的工程建在 `D:\STM32CubeMX-6.11.1-Win\project\Source_Study\`。
>
> **依赖阶段：S0～S11 必须全部完成并验证通过**再开始本关。你需要已经会：
> S1 的时钟树 / GPIO / NVIC、S2 的原生 FreeRTOS、S6 的 USART1 串口收发、
> S9 的 Flash 参数页读写（`bsp_flash.h` / `param_storage.h`）、S11 的整体验证。
> 本关不再教 C 语言和 HAL 基础，所有代码都是"完整可敲"级别——照着敲就能跑。
>
> 本关对照答案：`Source\Bootloader\README.md`、`Source\Bootloader\Core\Inc\bl_conf.h`、
> `Source\Bootloader\Core\Src\main.c`、`Source\README.md` 第 9.1 节、
> `Source\LEARN_Bootloader_main.md`（逐行讲解，可作为卡住时的字典）。

---

## S12.0 这一关的目标

把原来"一个程序独占整片 Flash"的工程，拆成 **Bootloader（BL）+ App 两个独立工程**：

1. **上电先跑 BL**：BL 在 3 秒窗口内等升级命令；没人升级就自动跳到 App。
2. **能远程升级**：串口收整包新固件 → 校验 CRC16-MODBUS → 写标志 → 重启 → BL 搬到 App 区 → 跳新 App。
3. **坏包不覆盖**：固件先收进"备份区"，只写标志不碰 App；校验失败绝不擦 App。
4. **掉电能自恢复**：写到一半断电，下次上电从备份区自动重搬一次。
5. **App 业务逻辑一行不改**：只改链接地址和向量表偏移。

> 为什么难？因为这是唯一一关要同时理解 **Flash 分区、链接脚本、向量表重定位、Cortex-M3 启动流程、串口状态机、CRC 校验、HAL Flash 驱动**。
> 但拆开看，每一步都很朴素。跟着本关走，先建 BL 工程跑通跳转，再加收包，最后测坏包和断电。

---

## S12.1 硬件接线

和 S1 几乎一样，重点确认串口（升级全靠它）：

| 对象 | 接法 | 本阶段是否要动 |
|---|---|---|
| ST-Link | SWDIO / SWCK / GND / 3.3V → 板载调试排针 | **要接**（烧 BL 和 App） |
| 板载 USB 线 | 接 PC：供电 + CH340 串口 | **要接**（升级通道） |
| USART1 TX/RX | PA9 / PA10（板载 CH340 已连好，无需跳线） | 确认，不要接到别的串口 |
| LED0 / LED1 | 板载 PB5 / PE5，高电平点亮 | 不用接，BL 用它指示状态 |
| LCD / DHT11 / 电位器 | 与 App 一致 | 不用动，跳到 App 后照常工作 |

> 供电二选一：ST-Link 3.3V 或 USB，不要同时怼两路。
> CH340 驱动要装好，设备管理器里能看到 COM 号，升级工具要用。

**LED 状态约定（BL 阶段）**：

| LED0(PB5) | LED1(PE5) | 含义 |
|---|---|---|
| 灭 | 亮（红灯） | BL 运行中，等待命令 |
| 灭 | 灭 | 正在收包 / 准备跳转 |
| 亮（绿灯） | 灭 | 升级搬运成功 |
| 跳转后 | 跳转后 | 由 App 接管，与本表无关 |

---

## S12.2 Flash 分区表（先背下来，整关都靠它）

芯片 STM32F103ZET6：**512KB Flash，每页 2KB，共 256 页**。分区如下（每个起点都是 2KB 页边界）：

| 区 | 起始地址 | 大小 | 页范围 | 作用 |
|---|---|---|---|---|
| Bootloader | `0x08000000` | 32 KB | page 0~15 | 本关新建的 BL 工程 |
| App 运行区 | `0x08008000` | 224 KB | page 16~127 | 原来的 App（Source_Study） |
| 升级备份区 | `0x08040000` | 224 KB | page 128~239 | 新固件先整包收在这里 |
| IAP 标志页 | `0x08078000` | 2 KB | page 240 | 状态 / 版本 / CRC |
| 保留 | `0x08078800` | 28 KB | page 241~254 | 留空 |
| 参数页 | `0x0807F800` | 2 KB | page 255 | **App 的掉电参数，绝对不动** |

地址空间直觉图：

```
0x08000000  +--------------------------+  Bootloader 32 KB   <- BL 链接基址
0x08008000  +--------------------------+  App        224 KB  <- App 链接基址
0x08040000  +--------------------------+  Download   224 KB  <- 收包缓冲区
0x08078000  +--------------------------+  IAP flag     2 KB  <- 24 字节状态结构
0x08078800  +--------------------------+  reserved    28 KB
0x0807F800  +--------------------------+  App param    2 KB  <- S8 的参数页，保持不动
0x08080000  +--------------------------+
```

**三条铁律**：

1. BL 只能写 `0x08000000~0x08007FFF`（自己的 32KB）和 `0x08040000` 起的备份区、标志页。
2. App 的链接基址必须是 `0x08008000`，长度 224KB，**不能再用 512K 把整片占满**——否则链接器会把代码排到备份区和参数页上去。
3. 参数页 `0x0807F800` 谁都不能擦。App 侧 `bsp_flash.h` 里那个地址保持原样。

---

## S12.3 升级完整流程（把这张图刻进脑子）

```
【上位机】                              【Bootloader】                    【App】
   |                                         |                              |
   |  串口 115200：START -> DATA×N -> END    |                              |
   | --------------------------------------> |                              |
   |                                         | ① 擦备份区(0x08040000)        |
   |                                         | ② 逐包写备份区(半字写入)       |
   |                                         | ③ END 后整包 CRC16 校验        |
   |           ACK / NACK  <---------------- |                              |
   |                                         | ④ 校验通过 -> 写 PENDING 标志   |
   |                                         | ⑤ 复位 (NVIC_SystemReset)     |
   |                                         |                              |
   |                   上电 -> BL 重新运行    |                              |
   |                                         | ⑥ 读标志页=PENDING            |
   |                                         | ⑦ 重验备份区整包 CRC           |
   |                                         | ⑧ 擦 App 区 -> 半字搬运        |
   |                                         | ⑨ 回读 App 区 CRC 校验         |
   |                                         | ⑩ 写 NORMAL + app_crc          |
   |                                         | ⑪ 检查栈顶/复位向量合法性       |
   |                                         | ⑫ 关中断 -> VTOR=0x08008000    |
   |                                         |    -> 设 MSP -> 跳 App -------> | 运行新固件
```

**坏包保护**：步骤 ③ 不通过 → 写 FAILED，**不执行 ⑧**（不擦 App），旧 App 完好。
收包超时（2 秒无下一包）→ 回退到原状态，直接启动旧 App。

**掉电自恢复**：标志页里存了 `app_crc`（App 被确认完好时的指纹）。若上次写到一半断电，
`state=NORMAL` 但 App 实际 CRC 与 `app_crc` 不符 → 下次上电自动从备份区（好包还在）重搬一次。
代价只是每次启动读 224KB 算 CRC（几十毫秒），换取"变砖后能自愈"。

**串口协议帧**（上位机和 BL 共用）：

```
AA | CMD | LEN | DATA[LEN] | CRC16_LO | CRC16_HI
CRC 范围：CMD + LEN + DATA（不含帧头 AA），CRC16-MODBUS（0xA001 / 0xFFFF），低字节在前。
```

| CMD | 方向 | DATA |
|---|---|---|
| `0x10` START | 下位→BL | size(u32 LE) + fw_crc(u16 LE) |
| `0x11` DATA | 下位→BL | seq(u16 LE) + payload(≤128B，偶数长度) |
| `0x12` END | 下位→BL | 无 |
| `0x13` QUERY | 下位→BL | 无 → 回 `0x93` + state/size/fw_crc/app_crc/version |
| `0x14` JUMP | 下位→BL | 无（可选，跳过 3 秒等待直接跳 App） |
| `0x90` ACK | BL→下位 | status：0=OK，1=FAIL |
| `0x9F` NACK | BL→下位 | status：0=OK，1=FAIL |

超时：空闲 3 秒无命令自动跳 App；收包中每包 2 秒超时则回退并启动旧 App。

---

## S12.4 CubeMX 配置

### S12.4.1 新建独立 Bootloader 工程（独立 .ioc）

**关键：BL 和 App 是两个独立的 CubeMX 工程、两份独立的 .ioc，不是在同一个工程里加文件。**

1. CubeMX 6.11 → File → New Project → 选 `STM32F103ZET6`（LQFP144）→ Start Project。
2. Project Manager：
   - Project Name：`Bootloader_Study`
   - Project Location：`D:\STM32CubeMX-6.11.1-Win\project`
   - Toolchain/IDE：**CMake**
   - Code Generator：默认（Copy only the necessary library files）
3. 生成后目录里应有：`Core/`、`Drivers/`、`cmake/`、`CMakeLists.txt`、`CMakePresets.json`、
   `STM32F103ZETx_FLASH.ld`、`startup_stm32f103xe.s`。**这份 .ioc 只属于 BL**。
4. App 还是你原来那份 `Source_Study` 工程和 .ioc，**不要重新生成覆盖它**——S12 对 App 只改两个文件（见 S12.4.4）。

### S12.4.2 时钟 / GPIO / USART1 与 App 保持一致

BL 工程按下面的配置（和 App 工程 S1 的设置对齐，跳转后才不会"时钟错乱"）：

| 配置项 | 值 | 说明 |
|---|---|---|
| SYS → Debug | Serial Wire | 别选 No debug，否则 ST-Link 连不上 |
| SYS → Timebase Source | **SysTick** | BL **不用 FreeRTOS**，HAL 时基用 SysTick 即可（与 App 的 TIM1 不同，但跳转时会关掉） |
| RCC → HSE | Crystal/Ceramic Resonator |板载 8MHz 晶振 |
| Clock Configuration | HSE → PLL ×9 → SYSCLK 72MHz，AHB/1、APB1/2、APB2/1 | 与 App 一致 |
| PB5 | GPIO_Output，No pull，User Label = `LED0` | BL 红灯 |
| PE5 | GPIO_Output，No pull，User Label = `LED1` | BL 绿灯 |
| USART1 | PA9(TX)/PA10(RX)，115200-8-N-1，Mode=TX_RX，异步 | **和 App 完全一致的波特率** |

### S12.4.3 NVIC 优先级

BL 是裸机，没有 FreeRTOS 的 ≥5 限制，但要注意：

| 中断 | Preemption Priority | 说明 |
|---|---|---|
| USART1_IRQn | **0**（默认即可） | BL 里 `HAL_UART_RxCpltCallback()` 只入环形缓冲，必须能打断主循环 |
| SysTick | 0（默认） | BL 的 HAL 时基 |

> App 侧的 EXTI 优先级保持 S1 的 6 不变，本关不动 App 的 NVIC。
> 跳转前 BL 会 `__disable_irq()`，App 在 `SystemInit`/`HAL_Init` 里会重新打开中断。

### S12.4.4 App 工程的两处精确修改（链接脚本 + system 文件）

**App 的业务逻辑（Core/Src/main.c）一行都不用改。** 只改下面两个地方。

#### 修改 1：`Source_Study\STM32F103ZETx_FLASH.ld`（只改 MEMORY 块）

整份脚本从原工程复制过来即可（`.isr_vector`、`.text`、`.data` 那些大段不用动），
**只把 MEMORY 块里的 FLASH 行**由：

```
FLASH (rx)      : ORIGIN = 0x08000000, LENGTH = 512K
```

改成（保留原工程已有的三行注释）：

```
/* IAP: 前 32KB 给 Bootloader，App 从 0x08008000 起，最大 224KB。
   0x08040000 起为升级备份区，0x08078000 为 IAP 标志页，
   0x0807F800 仍为参数页（见 bsp_flash.h）。 */
FLASH (rx)      : ORIGIN = 0x08008000, LENGTH = 224K
```

> `_estack`、`.isr_vector` 等段全部沿用原脚本，不要删。改完编译，
> 用 `arm-none-eabi-objdump -h build\Debug\Source_Study.elf` 看 `.isr_vector` 的地址应是 `0x08008000`。

#### 修改 2：`Source_Study\Core\Src\system_stm32f1xx.c`（两处精确行）

这个文件是 ST 生成的系统文件，**只动宏定义区，SystemInit 函数体不用改**。

第 96 行附近，把原来的注释行：

```c
/* #define USER_VECT_TAB_ADDRESS */
```

改为（打开宏并加注释）：

```c
#define USER_VECT_TAB_ADDRESS   /* IAP: App 运行在 0x08008000，必须重定位向量表 */
```

第 108~111 行附近，`#else` 分支里把偏移宏由 `0x00000000U` 改为 `0x00008000U`：

```c
#else
#define VECT_TAB_BASE_ADDRESS   FLASH_BASE      /* 向量表基址 = Flash 起始 */
#define VECT_TAB_OFFSET         0x00008000U     /* App 区偏移 32KB (Bootloader 占用) */
#endif /* VECT_TAB_SRAM */
```

> `VECT_TAB_OFFSET` 必须是 `0x200` 的整数倍，`0x8000` 满足。
> `SystemInit()` 里的 `SCB->VTOR = VECT_TAB_BASE_ADDRESS | VECT_TAB_OFFSET;` 是 ST 写好的，不用改。
> BL 自己的 `system_stm32f1xx.c` 副本**保持原样**（`USER_VECT_TAB_ADDRESS` 注释掉，偏移 0），因为 BL 就跑在 `0x08000000`。

---

## S12.5 完整可敲代码

> 敲法约定：
> - CubeMX 生成的文件里，**HAL 驱动、`startup_stm32f103xe.s`、`stm32f1xx_it.c`、`stm32f1xx_hal_msp.c`、`syscalls.c`、`sysmem.c`、`system_stm32f1xx.c` 都不要敲**，保留 CubeMX 生成版本即可。
> - 你只需要亲手敲两个文件：`Core\Inc\bl_conf.h`（整份）和 `Core\Src\main.c`（整份替换 CubeMX 生成的 main.c）。
> - 链接脚本按 S12.4.4 复制+改行，system 文件按 S12.4.4 改两行。
> - 下面两份代码与 `Source\Bootloader` 原工程**一字不差**，可直接对着敲。

### 文件 1：`Bootloader_Study\Core\Inc\bl_conf.h`（整份敲）

```c
#ifndef __BL_CONF_H
#define __BL_CONF_H

#include <stdint.h>
#include "stm32f1xx_hal.h"

/* =========================================================================
 * Flash layout - STM32F103ZET6: 512 KB, 2 KB per page (256 pages)
 *
 *   0x08000000  +--------------------------+  Bootloader  32 KB (page 0~15)
 *   0x08008000  +--------------------------+  App         224 KB (page 16~127)
 *   0x08040000  +--------------------------+  Download    224 KB (page 128~239)
 *   0x08078000  +--------------------------+  IAP flag      2 KB (page 240)
 *   0x08078800  +--------------------------+  reserved     28 KB (page 241~254)
 *   0x0807F800  +--------------------------+  App param     2 KB (page 255)
 *   0x08080000  +--------------------------+
 *
 * 升级包先整包收进 DOWNLOAD 区，校验 CRC 通过后才写标志；上电由 BL
 * 校验 DOWNLOAD -> 擦写 APP -> 回读校验 -> 跳 App。校验失败绝不擦 APP，
 * 因此"坏包不覆盖正在运行的程序"。写入中途掉电则由 app_crc 不一致
 * 在下次上电自动重搬一次（DOWNLOAD 里的好包还在），实现低成本自恢复。
 * ========================================================================= */
#define BL_FLASH_BASE           ( 0x08000000UL )
#define BL_FLASH_SIZE           ( 32U * 1024U )          /* 0x08000000~0x08007FFF */

#define APP_FLASH_ADDR          ( 0x08008000UL )
#define APP_FLASH_SIZE          ( 224U * 1024U )         /* 0x08008000~0x0803FFFF */
#define APP_FLASH_PAGES         ( APP_FLASH_SIZE / 2048U )

#define DL_FLASH_ADDR           ( 0x08040000UL )
#define DL_FLASH_SIZE           ( 224U * 1024U )         /* 0x08040000~0x08077FFF */
#define DL_FLASH_PAGES          ( DL_FLASH_SIZE / 2048U )

#define BL_FLAG_ADDR            ( 0x08078000UL )
#define BL_PAGE_SIZE            ( 2048U )   /* ZET6: 2KB/页，避免与 HAL 的 FLASH_PAGE_SIZE 重名 */
#define FW_VERSION              ( 0x0100U )

/* 板载 LED：升级过程的状态指示 */
#define BL_LED0_GPIO_Port       GPIOB
#define BL_LED0_Pin             GPIO_PIN_5
#define BL_LED1_GPIO_Port       GPIOE
#define BL_LED1_Pin             GPIO_PIN_5

/* =========================================================================
 * IAP flag page (24 bytes, CRC16-MODBUS over bytes[0..19])
 * ========================================================================= */
#define BL_FLAG_MAGIC           ( 0x424F4F54UL )         /* "BOOT" */

typedef enum
{
    BL_ST_EMPTY      = 0U,      /* 未写过 / 首次上电 */
    BL_ST_NORMAL     = 1U,      /* App 有效，正常启动 */
    BL_ST_DOWNLOAD   = 2U,      /* 正在收包（掉电后视为无效） */
    BL_ST_PENDING    = 3U,      /* 收到完整包，等上电搬运 */
    BL_ST_FAILED     = 4U       /* 升级失败，保留旧 App */
} bl_state_t;

typedef struct
{
    uint32_t magic;             /* 0: BL_FLAG_MAGIC */
    uint8_t  state;             /* 4: bl_state_t */
    uint8_t  rsv0[ 3 ];         /* 5~7 */
    uint32_t fw_size;           /* 8: 固件字节数（已按偶数填充） */
    uint16_t fw_crc;            /* 12: 固件 CRC16 */
    uint16_t app_crc;           /* 14: 搬进 APP 后的 CRC16，用于掉电检测 */
    uint16_t version;           /* 16: FW_VERSION */
    uint16_t rsv1;              /* 18 */
    uint16_t crc;               /* 20: CRC16-MODBUS(data[0..19]) */
    uint16_t rsv2;              /* 22 */
} bl_flag_t;                    /* 24 bytes */

/* =========================================================================
 * 串口升级协议（与 App 的自定义协议同风格）
 *   AA | CMD | LEN | DATA[LEN] | CRC16_LO | CRC16_HI
 *   CRC 范围：CMD + LEN + DATA，CRC16-MODBUS，低字节在前。
 *
 *   CMD 0x10 START : DATA = size(u32 LE) + crc(u16 LE)  -> ACK 0x90
 *   CMD 0x11 DATA  : DATA = seq(u16 LE) + payload(<=128, 偶数) -> ACK 0x90
 *   CMD 0x12 END   : DATA = 0                            -> ACK 0x90 / NACK 0x9F
 *   CMD 0x13 QUERY : DATA = 0                            -> 0x93 + 状态
 *   CMD 0x14 JUMP  : DATA = 0                            -> ACK 0x90 后跳 App
 *
 *   ACK  DATA = status(1 字节)：0 = OK，1 = FAIL
 *   QUERY DATA = state(u8) + size(u32 LE) + crc(u16 LE) + app_crc(u16) + ver(u16)
 * ========================================================================= */
#define BL_FRAME_HEAD           ( 0xAAU )
#define BL_PKT_PAYLOAD_MAX      ( 128U )

#define BL_CMD_START            ( 0x10U )
#define BL_CMD_DATA             ( 0x11U )
#define BL_CMD_END              ( 0x12U )
#define BL_CMD_QUERY            ( 0x13U )
#define BL_CMD_JUMP             ( 0x14U )
#define BL_CMD_ACK              ( 0x90U )
#define BL_CMD_NACK             ( 0x9FU )
#define BL_CMD_STATUS           ( 0x93U )

#define BL_ACK_OK               ( 0x00U )
#define BL_ACK_FAIL             ( 0x01U )

#define BL_FRAME_LEN_MAX        ( BL_PKT_PAYLOAD_MAX + 2U )  /* DATA: seq + payload */
#define BL_RX_FRAME_MAX         ( 3U + BL_FRAME_LEN_MAX + 2U )  /* 135 */
#define BL_BAUD                 ( 115200UL )

/* 等待第一条命令的窗口；开始收包后每包独立超时 */
#define BL_CMD_WAIT_MS          ( 3000UL )
#define BL_PKT_WAIT_MS          ( 2000UL )

/* ---- 模块接口 ---- */
extern UART_HandleTypeDef blUart;

uint16_t BL_CRC16( const uint8_t *data, uint16_t len );
void     BL_FlagLoad( bl_flag_t *f );
int      BL_FlagSave( const bl_flag_t *f );
void     BL_LED_Set( uint8_t led0, uint8_t led1 );
void     BL_JumpToApp( void );
void     BL_UartSend( const uint8_t *buf, uint16_t len );
uint16_t BL_UartTake( uint8_t *buf, uint16_t maxLen );

#endif /* __BL_CONF_H */
```

### 文件 2：`Bootloader_Study\Core\Src\main.c`（整份敲，替换 CubeMX 生成的 main.c）

```c
/* ============================================================================
 * bootloader - 双区 IAP 引导程序 (STM32F103ZET6)
 *
 * 职责：
 *   1. 上电读标志页，判断是否有待升级固件
 *   2. 校验 DOWNLOAD 区整包 CRC -> 擦写 APP 区 -> 回读校验
 *   3. 向量表重定位 -> 跳转 App
 *   4. 通过 USART1 接收固件包（START/DATA/END），坏包不碰 App
 *   5. 写入中途掉电：app_crc 不一致时下次上电自动从 DOWNLOAD 重搬
 *
 * 本工程不使用 FreeRTOS，HAL 时基用 SysTick，位于 Flash 0x08000000，32KB。
 * ========================================================================== */
#include "bl_conf.h"
#include <string.h>

/* -------------------- 全局句柄 -------------------- */
UART_HandleTypeDef blUart;

/* -------------------- 接收环形缓冲（ISR 写，主循环读） -------------------- */
#define BL_RX_RING_SIZE  256U
static volatile uint8_t  s_rxRing[ BL_RX_RING_SIZE ];
static volatile uint16_t s_rxHead = 0U;
static volatile uint16_t s_rxTail = 0U;
static uint8_t           s_rxByte = 0U;          /* HAL_UART_Receive_IT 的目标 */

/* -------------------- 帧解析 -------------------- */
static uint8_t  s_frame[ BL_RX_FRAME_MAX ];
static uint16_t s_frameLen = 0U;
static uint16_t s_frameNeed = 0U;
static uint8_t  s_inFrame = 0U;

/* -------------------- 升级运行时状态 -------------------- */
static bl_flag_t s_flag;
static uint32_t  s_fwSize = 0U;
static uint16_t  s_fwCrc = 0U;
static uint16_t  s_expectSeq = 0U;
static uint32_t  s_recvLen = 0U;
static uint8_t   s_state = BL_ST_EMPTY;          /* 当前协议态机状态（不一定等于 s_flag.state） */
static uint8_t   s_prevState = BL_ST_EMPTY;
static uint8_t   s_resetReq = 0U;
static uint8_t   s_jumpReq = 0U;
static uint8_t   s_bootFail = 0U;   /* 搬运失败：本轮不跳 App，留待下次重试 */

/* -------------------- 函数原型 -------------------- */
static void     SystemClock_Config( void );
static void     MX_GPIO_Init( void );
static void     MX_USART1_UART_Init( void );

static uint16_t BL_CRC16Cont( uint16_t crc, const uint8_t *data, uint32_t len );
static uint16_t BL_CRC16Flash( uint32_t addr, uint32_t size );
static uint16_t BL_CRC16Imm( const uint8_t *data, uint16_t len );
static int      BL_FlashRead( uint32_t addr, uint8_t *dst, uint16_t len );
static int      BL_FlashErase( uint32_t addr, uint32_t pages );
static int      BL_FlashWrite( uint32_t addr, const uint16_t *hw, uint32_t count );
static int      BL_Verify( uint32_t addr, uint32_t size, uint16_t crc );
static int      BL_CopyToApp( uint32_t size );
static uint16_t BL_BuildFrame( uint8_t cmd, const uint8_t *data, uint16_t dlen,
                               uint8_t *out );
static void     BL_ProcessFrame( void );
static void     BL_BootDecision( void );

void Error_Handler( void );

/* -------------------- 对外接口实现（声明见 bl_conf.h） -------------------- */
uint16_t BL_CRC16( const uint8_t *data, uint16_t len )
{
    return BL_CRC16Imm( data, len );
}

void BL_LED_Set( uint8_t led0, uint8_t led1 )
{
    HAL_GPIO_WritePin( BL_LED0_GPIO_Port, BL_LED0_Pin,
                       led0 ? GPIO_PIN_SET : GPIO_PIN_RESET );
    HAL_GPIO_WritePin( BL_LED1_GPIO_Port, BL_LED1_Pin,
                       led1 ? GPIO_PIN_SET : GPIO_PIN_RESET );
}

void BL_UartSend( const uint8_t *buf, uint16_t len )
{
    ( void ) HAL_UART_Transmit( &blUart, ( uint8_t * ) buf, len, 1000U );
}

uint16_t BL_UartTake( uint8_t *buf, uint16_t maxLen )
{
    uint16_t n = 0U;

    while( ( n < maxLen ) && ( s_rxTail != s_rxHead ) )
    {
        buf[ n++ ] = s_rxRing[ s_rxTail ];
        s_rxTail = ( uint16_t ) ( ( s_rxTail + 1U ) % BL_RX_RING_SIZE );
    }

    return n;
}

/* ========================================================================== */
int main( void )
{
    uint32_t cmdDeadline;
    uint8_t  b;

    HAL_Init();
    SystemClock_Config();
    MX_GPIO_Init();
    MX_USART1_UART_Init();

    BL_LED_Set( 0U, 1U );               /* 红灯亮：Bootloader 运行中 */

    /* 从标志页恢复状态；无有效标志则按 EMPTY 处理（首次上电） */
    BL_FlagLoad( &s_flag );
    s_state     = s_flag.state;
    s_prevState = ( s_state == BL_ST_DOWNLOAD ) ? BL_ST_NORMAL : s_state;

    /* 上电决策：搬运 / 自恢复 / 保持旧 App */
    BL_BootDecision();

    /* 给上位机 3 秒命令窗口；期间收到任意合法帧会续期 */
    cmdDeadline = HAL_GetTick() + BL_CMD_WAIT_MS;

    for( ;; )
    {
        while( BL_UartTake( &b, 1U ) != 0U )
        {
            if( s_inFrame == 0U )
            {
                if( b == BL_FRAME_HEAD )
                {
                    s_frame[ 0 ] = b;
                    s_frameLen   = 1U;
                    s_frameNeed  = 0U;
                    s_inFrame    = 1U;
                }
                continue;
            }

            /* 收满 3 字节（头+CMD+LEN）后算出整帧长度，LEN 做上限保护 */
            if( s_frameLen == 3U )
            {
                if( s_frame[ 2 ] > ( BL_PKT_PAYLOAD_MAX + 2U ) )
                {
                    s_frameLen = 0U;
                    s_inFrame  = 0U;
                    continue;
                }
                s_frameNeed = 3U + ( uint16_t ) s_frame[ 2 ] + 2U;
            }

            if( s_frameLen < BL_RX_FRAME_MAX )
            {
                s_frame[ s_frameLen++ ] = b;
            }
            else
            {
                s_frameLen = 0U;
                s_inFrame  = 0U;
                continue;
            }

            if( ( s_frameNeed != 0U ) && ( s_frameLen >= s_frameNeed ) )
            {
                BL_ProcessFrame();
                s_frameLen  = 0U;
                s_frameNeed = 0U;
                s_inFrame   = 0U;
                cmdDeadline = HAL_GetTick() + BL_CMD_WAIT_MS;
            }
        }

        /* 收包超时：Abort 后回退到原状态，App 未被触碰，直接启动 */
        if( ( s_bootFail == 0U )                       &&
            ( s_state == BL_ST_DOWNLOAD )              &&
            ( ( int32_t ) ( HAL_GetTick() - cmdDeadline ) >= 0 ) )
        {
            s_flag.state = s_prevState;
            BL_FlagSave( &s_flag );
            s_state = s_prevState;
            s_jumpReq = 1U;
        }
        /* 空闲窗口到期且没有正在下载 -> 启动 App */
        else if( ( s_bootFail == 0U )                   &&
                 ( s_state != BL_ST_DOWNLOAD )          &&
                 ( ( int32_t ) ( HAL_GetTick() - cmdDeadline ) >= 0 ) )
        {
            s_jumpReq = 1U;
        }

        if( s_resetReq != 0U )
        {
            NVIC_SystemReset();
        }

        if( s_jumpReq != 0U )
        {
            BL_LED_Set( 0U, 0U );
            BL_JumpToApp();             /* 只有向量合法才会跳；否则原地等 */
            cmdDeadline = HAL_GetTick() + BL_CMD_WAIT_MS;
            s_jumpReq = 0U;             /* 向量非法时继续等待命令 */
        }
    }
}

/* ========================================================================== */
static void BL_BootDecision( void )
{
    /* 情况 1：上次 END 成功，标志为 PENDING -> 上电搬运 */
    if( ( s_flag.state == BL_ST_PENDING ) &&
        BL_Verify( DL_FLASH_ADDR, s_flag.fw_size, s_flag.fw_crc ) )
    {
        if( BL_CopyToApp( s_flag.fw_size ) &&
            BL_Verify( APP_FLASH_ADDR, s_flag.fw_size, s_flag.fw_crc ) )
        {
            s_flag.state   = BL_ST_NORMAL;
            s_flag.app_crc = s_flag.fw_crc;
            s_state        = BL_ST_NORMAL;
            BL_LED_Set( 1U, 0U );       /* 绿灯亮：升级成功 */
        }
        else
        {
            /* 搬运/回读失败：保持 PENDING 以便下次上电重试，本轮不跳 App */
            s_flag.state = BL_ST_PENDING;
            s_state      = BL_ST_PENDING;
            s_bootFail   = 1U;
        }
        BL_FlagSave( &s_flag );
        return;
    }

    /* 情况 2：PENDING 但整包已损坏 -> 标记失败，保留旧 App */
    if( s_flag.state == BL_ST_PENDING )
    {
        s_flag.state = BL_ST_FAILED;
        s_state      = BL_ST_FAILED;
        BL_FlagSave( &s_flag );
        return;
    }

    /* 情况 3：NORMAL 但 App CRC 对不上（上次写入掉电）-> 从 DOWNLOAD 重搬 */
    if( ( s_flag.state == BL_ST_NORMAL )               &&
        ( s_flag.fw_size > 0U )                        &&
        ( s_flag.fw_size <= APP_FLASH_SIZE )           &&
        ( !BL_Verify( APP_FLASH_ADDR, s_flag.fw_size,
                      s_flag.app_crc ) )               &&
        BL_Verify( DL_FLASH_ADDR, s_flag.fw_size, s_flag.fw_crc ) )
    {
        if( BL_CopyToApp( s_flag.fw_size ) &&
            BL_Verify( APP_FLASH_ADDR, s_flag.fw_size, s_flag.fw_crc ) )
        {
            s_flag.app_crc = s_flag.fw_crc;
            s_flag.state   = BL_ST_NORMAL;
            s_state        = BL_ST_NORMAL;
            BL_FlagSave( &s_flag );
        }
        else
        {
            /* 保留 NORMAL，下次上电继续重试；本轮不跳这个可疑 App */
            s_flag.state = BL_ST_NORMAL;
            s_state      = BL_ST_NORMAL;
            s_bootFail   = 1U;
            BL_FlagSave( &s_flag );
        }
    }
}

/* ========================================================================== */
static void BL_ProcessFrame( void )
{
    uint8_t  cmd = s_frame[ 1 ];
    uint8_t  len = s_frame[ 2 ];
    uint16_t crcRecv, crcCalc;
    uint8_t  tx[ 16 ];
    uint16_t txLen = 0U;
    uint8_t  ack = BL_ACK_OK;

    /* CRC 覆盖 CMD + LEN + DATA */
    crcCalc  = BL_CRC16Imm( &s_frame[ 1 ], ( uint16_t ) ( 2U + len ) );
    crcRecv  = ( uint16_t ) s_frame[ 3U + len ] |
               ( ( uint16_t ) s_frame[ 4U + len ] << 8 );
    if( crcCalc != crcRecv )
    {
        return;                          /* 坏帧静默丢弃 */
    }

    switch( cmd )
    {
        case BL_CMD_START:
        {
            uint32_t size;
            uint16_t crc;

            if( ( len != 6U ) || ( s_state == BL_ST_DOWNLOAD ) )
            {
                ack = BL_ACK_FAIL;
                break;
            }

            size = ( uint32_t ) s_frame[ 3 ] |
                   ( ( uint32_t ) s_frame[ 4 ] << 8 ) |
                   ( ( uint32_t ) s_frame[ 5 ] << 16 ) |
                   ( ( uint32_t ) s_frame[ 6 ] << 24 );
            crc  = ( uint16_t ) s_frame[ 7 ] |
                   ( ( uint16_t ) s_frame[ 8 ] << 8 );

            if( ( size < 4U ) || ( size > DL_FLASH_SIZE ) || ( ( size & 1U ) != 0U ) )
            {
                ack = BL_ACK_FAIL;
                break;
            }

            if( !BL_FlashErase( DL_FLASH_ADDR, size / BL_PAGE_SIZE +
                                ( ( size % BL_PAGE_SIZE ) ? 1U : 0U ) ) )
            {
                ack = BL_ACK_FAIL;
                break;
            }

            s_fwSize    = size;
            s_fwCrc     = crc;
            s_recvLen   = 0U;
            s_expectSeq = 0U;
            s_prevState = ( s_flag.state == BL_ST_DOWNLOAD ) ? BL_ST_NORMAL
                                                            : s_flag.state;
            s_flag.state = BL_ST_DOWNLOAD;
            s_flag.fw_size = size;
            s_flag.fw_crc  = crc;
            BL_FlagSave( &s_flag );
            s_state = BL_ST_DOWNLOAD;
            BL_LED_Set( 0U, 0U );        /* 灭灯：正在收包 */
            break;
        }

        case BL_CMD_DATA:
        {
            uint16_t seq;
            uint16_t plen;
            uint16_t hw[ BL_PKT_PAYLOAD_MAX / 2U ];

            if( ( s_state != BL_ST_DOWNLOAD ) || ( len < 3U ) ||
                ( len > ( BL_PKT_PAYLOAD_MAX + 2U ) ) )
            {
                ack = BL_ACK_FAIL;
                break;
            }

            seq  = ( uint16_t ) s_frame[ 3 ] | ( ( uint16_t ) s_frame[ 4 ] << 8 );
            plen = ( uint16_t ) ( len - 2U );

            if( ( seq != s_expectSeq ) || ( plen == 0U ) || ( ( plen & 1U ) != 0U ) ||
                ( ( s_recvLen + plen ) > s_fwSize ) )
            {
                ack = BL_ACK_FAIL;
                break;
            }

            for( uint16_t i = 0U; i < plen; i += 2U )
            {
                hw[ i / 2U ] = ( uint16_t ) s_frame[ 5U + i ] |
                               ( ( uint16_t ) s_frame[ 6U + i ] << 8 );
            }

            if( !BL_FlashWrite( DL_FLASH_ADDR + s_recvLen, hw, ( uint16_t ) ( plen / 2U ) ) )
            {
                ack = BL_ACK_FAIL;
                break;
            }

            s_recvLen   += plen;
            s_expectSeq++;
            break;
        }

        case BL_CMD_END:
        {
            if( ( s_state != BL_ST_DOWNLOAD ) || ( len != 0U ) ||
                ( s_recvLen != s_fwSize ) ||
                !BL_Verify( DL_FLASH_ADDR, s_fwSize, s_fwCrc ) )
            {
                s_flag.state = BL_ST_FAILED;
                BL_FlagSave( &s_flag );
                s_state = BL_ST_FAILED;
                ack = BL_ACK_FAIL;
                break;
            }

            /* 整包 OK：只标记，不擦 App；重启后由 BL_BootDecision 搬运 */
            s_flag.state = BL_ST_PENDING;
            BL_FlagSave( &s_flag );
            s_state    = BL_ST_PENDING;
            s_resetReq = 1U;
            break;
        }

        case BL_CMD_QUERY:
        {
            if( len != 0U )
            {
                ack = BL_ACK_FAIL;
                break;
            }
            tx[ 0 ] = BL_FRAME_HEAD;
            tx[ 1 ] = BL_CMD_STATUS;
            tx[ 2 ] = 11U;   /* state1 + size4 + crc2 + app_crc2 + ver2 */
            tx[ 3 ] = s_state;
            tx[ 4 ] = ( uint8_t ) ( s_fwSize & 0xFFU );
            tx[ 5 ] = ( uint8_t ) ( ( s_fwSize >> 8 ) & 0xFFU );
            tx[ 6 ] = ( uint8_t ) ( ( s_fwSize >> 16 ) & 0xFFU );
            tx[ 7 ] = ( uint8_t ) ( ( s_fwSize >> 24 ) & 0xFFU );
            tx[ 8 ] = ( uint8_t ) ( s_fwCrc & 0xFFU );
            tx[ 9 ] = ( uint8_t ) ( s_fwCrc >> 8 );
            tx[ 10 ] = ( uint8_t ) ( s_flag.app_crc & 0xFFU );
            tx[ 11 ] = ( uint8_t ) ( s_flag.app_crc >> 8 );
            tx[ 12 ] = ( uint8_t ) ( FW_VERSION & 0xFFU );
            tx[ 13 ] = ( uint8_t ) ( FW_VERSION >> 8 );
            {
                uint16_t c = BL_CRC16Imm( &tx[ 1 ], 13U );  /* CMD + LEN + 11B DATA */
                tx[ 14 ] = ( uint8_t ) ( c & 0xFFU );
                tx[ 15 ] = ( uint8_t ) ( c >> 8 );
            }
            BL_UartSend( tx, 16U );
            return;
        }

        case BL_CMD_JUMP:
        {
            if( len != 0U )
            {
                ack = BL_ACK_FAIL;
                break;
            }
            s_jumpReq = 1U;
            break;
        }

        default:
            return;                      /* 未知命令静默 */
    }

    /* 统一 ACK / NACK */
    if( cmd == BL_CMD_QUERY )
    {
        return;
    }
    txLen = BL_BuildFrame( ( ack == BL_ACK_OK ) ? BL_CMD_ACK : BL_CMD_NACK,
                           &ack, 1U, tx );
    BL_UartSend( tx, txLen );
}

/* ========================================================================== */
static uint16_t BL_BuildFrame( uint8_t cmd, const uint8_t *data, uint16_t dlen,
                               uint8_t *out )
{
    uint16_t crc;

    out[ 0 ] = BL_FRAME_HEAD;
    out[ 1 ] = cmd;
    out[ 2 ] = ( uint8_t ) dlen;

    if( dlen > 0U )
    {
        memcpy( &out[ 3 ], data, dlen );
    }

    crc      = BL_CRC16Imm( &out[ 1 ], ( uint16_t ) ( 2U + dlen ) );
    out[ 3U + dlen ]     = ( uint8_t ) ( crc & 0xFFU );
    out[ 4U + dlen ]     = ( uint8_t ) ( crc >> 8 );

    return ( uint16_t ) ( 5U + dlen );
}

/* ========================================================================== */
void BL_JumpToApp( void )
{
    uint32_t sp    = *( volatile uint32_t * ) APP_FLASH_ADDR;
    uint32_t reset = *( volatile uint32_t * ) ( APP_FLASH_ADDR + 4U );
    void ( *app )( void );

    /* 栈顶必须落在 64KB SRAM 内，复位向量必须落在 App 区 */
    if( ( ( sp & 0x2FFE0000UL ) != 0x20000000UL ) ||
        ( ( reset & 0xFF000000UL ) != 0x08000000UL ) ||
        ( reset < APP_FLASH_ADDR ) ||
        ( reset >= ( APP_FLASH_ADDR + APP_FLASH_SIZE ) ) )
    {
        return;                          /* 向量非法：留在 BL，继续等命令 */
    }

    HAL_UART_DeInit( &blUart );
    SysTick->CTRL = 0U;
    SysTick->LOAD = 0U;
    SysTick->VAL  = 0U;

    __disable_irq();
    SCB->VTOR = APP_FLASH_ADDR;          /* App 的 SystemInit 也会再设一次 */
    __set_MSP( sp );
    app = ( void ( * )( void ) ) reset;
    app();

    for( ;; )
    {
    }
}

/* ========================================================================== */
/* CRC16-MODBUS，多项式 0xA001，初值 0xFFFF。可分块累加，支持 > 64KB 镜像。 */
static uint16_t BL_CRC16Cont( uint16_t crc, const uint8_t *data, uint32_t len )
{
    for( uint32_t i = 0U; i < len; i++ )
    {
        crc ^= data[ i ];
        for( uint8_t b = 0U; b < 8U; b++ )
        {
            if( crc & 0x0001U )
            {
                crc = ( uint16_t ) ( ( crc >> 1 ) ^ 0xA001U );
            }
            else
            {
                crc >>= 1;
            }
        }
    }
    return crc;
}

static uint16_t BL_CRC16Flash( uint32_t addr, uint32_t size )
{
    const uint8_t *p = ( const uint8_t * ) addr;
    uint16_t crc = 0xFFFFU;

    while( size > 0U )
    {
        uint32_t chunk = ( size > 4096U ) ? 4096U : size;
        crc = BL_CRC16Cont( crc, p, chunk );
        p += chunk;
        size -= chunk;
    }
    return crc;
}

static uint16_t BL_CRC16Imm( const uint8_t *data, uint16_t len )
{
    return BL_CRC16Cont( 0xFFFFU, data, len );
}

/* -------------------- Flash 底层 -------------------- */
static int BL_FlashRead( uint32_t addr, uint8_t *dst, uint16_t len )
{
    const uint8_t *p = ( const uint8_t * ) addr;
    for( uint16_t i = 0U; i < len; i++ )
    {
        dst[ i ] = p[ i ];
    }
    return 1;
}

static int BL_FlashErase( uint32_t addr, uint32_t pages )
{
    FLASH_EraseInitTypeDef e;
    uint32_t pageErr = 0U;
    int ok;

    memset( &e, 0, sizeof( e ) );
    e.TypeErase   = FLASH_TYPEERASE_PAGES;
    e.PageAddress = addr;
    e.NbPages     = pages;

    HAL_FLASH_Unlock();
    ok = ( HAL_FLASHEx_Erase( &e, &pageErr ) == HAL_OK );
    HAL_FLASH_Lock();
    return ok;
}

static int BL_FlashWrite( uint32_t addr, const uint16_t *hw, uint32_t count )
{
    int ok = 1;

    HAL_FLASH_Unlock();
    /* count 是 uint32_t：固件可能超过 128KB，计数变量不能用 uint16_t，
     * 否则 i 在 65536 处回绕成 0，变成死循环。 */
    for( uint32_t i = 0U; i < count; i++ )
    {
        if( HAL_FLASH_Program( FLASH_TYPEPROGRAM_HALFWORD,
                               addr + ( uint32_t ) i * 2U, hw[ i ] ) != HAL_OK )
        {
            ok = 0;
            break;
        }
    }
    HAL_FLASH_Lock();
    return ok;
}

static int BL_Verify( uint32_t addr, uint32_t size, uint16_t crc )
{
    if( ( size == 0U ) || ( size > DL_FLASH_SIZE ) || ( ( size & 1U ) != 0U ) )
    {
        return 0;
    }
    return ( BL_CRC16Flash( addr, size ) == crc );
}

static int BL_CopyToApp( uint32_t size )
{
    uint32_t pages = size / BL_PAGE_SIZE +
                     ( ( size % BL_PAGE_SIZE ) ? 1U : 0U );

    if( ( size == 0U ) || ( size > APP_FLASH_SIZE ) )
    {
        return 0;
    }

    if( !BL_FlashErase( APP_FLASH_ADDR, pages ) )
    {
        return 0;
    }

    return BL_FlashWrite( APP_FLASH_ADDR,
                          ( const uint16_t * ) DL_FLASH_ADDR,
                          size / 2U );
}

/* -------------------- 标志页 -------------------- */
void BL_FlagLoad( bl_flag_t *f )
{
    uint8_t buf[ 24 ];
    uint16_t crc;

    memset( f, 0, sizeof( *f ) );
    BL_FlashRead( BL_FLAG_ADDR, buf, sizeof( buf ) );
    memcpy( f, buf, sizeof( buf ) );

    if( f->magic != BL_FLAG_MAGIC )
    {
        f->state = BL_ST_EMPTY;
        f->fw_size = 0U;
        f->app_crc = 0U;
        return;
    }

    crc = BL_CRC16Imm( buf, 20U );
    if( ( crc != f->crc ) || ( f->state > BL_ST_FAILED ) )
    {
        f->state = BL_ST_EMPTY;
        f->fw_size = 0U;
        f->app_crc = 0U;
    }
}

int BL_FlagSave( const bl_flag_t *f )
{
    uint8_t buf[ 24 ];
    uint16_t hw[ 12 ];
    bl_flag_t tmp = *f;

    tmp.magic = BL_FLAG_MAGIC;
    tmp.crc   = BL_CRC16Imm( ( const uint8_t * ) &tmp, 20U );
    memcpy( buf, &tmp, sizeof( buf ) );

    for( uint16_t i = 0U; i < 12U; i++ )
    {
        hw[ i ] = ( uint16_t ) buf[ i * 2U ] |
                  ( ( uint16_t ) buf[ i * 2U + 1U ] << 8 );
    }

    if( !BL_FlashErase( BL_FLAG_ADDR, 1U ) )
    {
        return 0;
    }
    return BL_FlashWrite( BL_FLAG_ADDR, hw, 12U );
}

/* -------------------- HAL 回调 -------------------- */
void HAL_UART_RxCpltCallback( UART_HandleTypeDef *huart )
{
    if( huart->Instance == USART1 )
    {
        uint16_t next = ( uint16_t ) ( ( s_rxHead + 1U ) % BL_RX_RING_SIZE );

        if( next != s_rxTail )           /* 满则丢弃，不覆盖未读字节 */
        {
            s_rxRing[ s_rxHead ] = s_rxByte;
            s_rxHead = next;
        }
        ( void ) HAL_UART_Receive_IT( &blUart, &s_rxByte, 1U );
    }
}

void Error_Handler( void )
{
    __disable_irq();
    for( ;; )
    {
    }
}

/* -------------------- 外设初始化 -------------------- */
static void MX_GPIO_Init( void )
{
    GPIO_InitTypeDef g;

    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOE_CLK_ENABLE();

    g.Mode  = GPIO_MODE_OUTPUT_PP;
    g.Pull  = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_LOW;

    g.Pin = BL_LED0_Pin;
    HAL_GPIO_Init( BL_LED0_GPIO_Port, &g );
    g.Pin = BL_LED1_Pin;
    HAL_GPIO_Init( BL_LED1_GPIO_Port, &g );
}

static void MX_USART1_UART_Init( void )
{
    blUart.Instance = USART1;
    blUart.Init.BaudRate = BL_BAUD;
    blUart.Init.WordLength = UART_WORDLENGTH_8B;
    blUart.Init.StopBits = UART_STOPBITS_1;
    blUart.Init.Parity = UART_PARITY_NONE;
    blUart.Init.Mode = UART_MODE_TX_RX;
    blUart.Init.HwFlowCtl = UART_HWCONTROL_NONE;
    blUart.Init.OverSampling = UART_OVERSAMPLING_16;

    if( HAL_UART_Init( &blUart ) != HAL_OK )
    {
        Error_Handler();
    }
    if( HAL_UART_Receive_IT( &blUart, &s_rxByte, 1U ) != HAL_OK )
    {
        Error_Handler();
    }
}

static void SystemClock_Config( void )
{
    RCC_OscInitTypeDef osc = { 0 };
    RCC_ClkInitTypeDef clk = { 0 };

    osc.OscillatorType = RCC_OSCILLATORTYPE_HSE;
    osc.HSEState       = RCC_HSE_ON;
    osc.HSEPredivValue = RCC_HSE_PREDIV_DIV1;
    osc.HSIState       = RCC_HSI_ON;
    osc.PLL.PLLState   = RCC_PLL_ON;
    osc.PLL.PLLSource  = RCC_PLLSOURCE_HSE;
    osc.PLL.PLLMUL     = RCC_PLL_MUL9;
    if( HAL_RCC_OscConfig( &osc ) != HAL_OK )
    {
        Error_Handler();
    }

    clk.ClockType      = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK |
                         RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
    clk.SYSCLKSource   = RCC_SYSCLKSOURCE_PLLCLK;
    clk.AHBCLKDivider  = RCC_SYSCLK_DIV1;
    clk.APB1CLKDivider = RCC_HCLK_DIV2;
    clk.APB2CLKDivider = RCC_HCLK_DIV1;
    if( HAL_RCC_ClockConfig( &clk, FLASH_LATENCY_2 ) != HAL_OK )
    {
        Error_Handler();
    }
}
```

### 代码里几个"必须理解"的点（否则以后出错不知道去哪找）

1. **环形缓冲为什么要 `volatile`**：`s_rxHead` 被中断改，主循环读；不加 `volatile` 编译器可能把它缓存在寄存器里，永远读到旧值 → 收不到数据。
2. **帧头只认 `0xAA`**：串口线上有噪声，看到 `0xAA` 才当一帧开始（帧同步）。CRC 只算 `CMD+LEN+DATA`，不算帧头。
3. **每收到一个合法帧就 `cmdDeadline = HAL_GetTick() + 3000` 续期**：升级包要发几十秒，不续期的话 3 秒一到就跳 App，永远传不完。
4. **START 擦的是 `DL_FLASH_ADDR`（备份区），不是 App 区**——这就是"坏包不覆盖"的物理保证。
5. **`BL_CopyToApp()` 从备份区按半字读到 App 区**：`HAL_FLASH_Program(FLASH_TYPEPROGRAM_HALFWORD, ...)`，STM32F1 的 Flash 最小写入单位就是 2 字节。
6. **`for(uint32_t i...)` 而不是 `uint16_t`**：固件 >128KB 时半字数 >65535，`uint16_t` 会在 65536 回绕成 0，死循环。
7. **标志页 24 字节，CRC 只覆盖前 20 字节**：magic("BOOT")/state/size/fw_crc/app_crc/version 都验，后 4 字节是校验和本身。标志本身坏了就当"第一次上电"，绝不冒险升级。
8. **跳转前 `__disable_irq()`**：VTOR 和栈是两步切换，中间来中断会用"新 VTOR + 旧栈"→ HardFault。
9. **栈顶掩码 `0x2FFE0000`**：ZET6 的 SRAM 末地址 `0x20010000`，若用 `0x2FFF0000` 会保留 bit16，把合法栈顶误判为非法。

---

## S12.6 CMakeLists 追加

### Bootloader 工程：`Bootloader_Study\CMakeLists.txt`（整份敲）

CubeMX 会生成一份带长注释的版本；直接用这份精简版替换（Directory 里其它 cmake 文件不用动）：

```cmake
cmake_minimum_required(VERSION 3.22)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Debug")
endif()

# 复用仓库根目录的工具链与链接脚本命名；CMAKE_SOURCE_DIR 为本目录，
# 因此 -T 会自动指向本目录的 STM32F103ZETx_FLASH.ld
set(CMAKE_PROJECT_NAME Bootloader_Study)
include("../cmake/gcc-arm-none-eabi.cmake")

enable_language(C ASM)
project(Bootloader_Study)

add_executable(Bootloader_Study)
add_subdirectory(cmake/stm32cubemx)

target_sources(Bootloader_Study PRIVATE
    Core/Src/main.c
    Core/Src/stm32f1xx_it.c
    Core/Src/stm32f1xx_hal_msp.c
    Core/Src/system_stm32f1xx.c
    Core/Src/syscalls.c
    Core/Src/sysmem.c
    startup_stm32f103xe.s
)

target_include_directories(Bootloader_Study PRIVATE
    Core/Inc
)

target_link_libraries(Bootloader_Study stm32cubemx)
```

> `Bootloader_Study\CMakePresets.json` 从原工程 `Source\Bootloader\CMakePresets.json` 复制即可（Debug / MinSizeRel 两个预设），不用改。
> 打开 `cmake\gcc-arm-none-eabi.cmake` 看一眼链接脚本名必须是 `STM32F103ZETx_FLASH.ld`；BL 目录下那份脚本按下面改。

### Bootloader 链接脚本：`Bootloader_Study\STM32F103ZETx_FLASH.ld`（只改一行）

整份脚本从 App 那份复制过来，**只把 MEMORY 块里的 FLASH 行**改成：

```
FLASH (rx)  : ORIGIN = 0x08000000, LENGTH = 32K
```

并把文件第一行注释改成 `/* Bootloader linker script: Flash 0x08000000, 32 KB (page 0~15). */`。
其余 `.isr_vector` / `.text` / `.data` 段一个字都不用动。

> 这一步做错的最典型症状：BL 编译出来 >32KB 链接报错（`-T` 脚本里 FLASH 只有 32K），
> 说明你的 BL 代码超了或者脚本没改对。`MinSizeRel` 预设能压小体积，原工程 BL 编译产物远小于 32KB。

### App 工程：CMakeLists **不需要追加**

App 侧 `Source_Study\CMakeLists.txt` 保持 S11 原样，S12 对 App 只改 S12.4.4 那两个文件。

---

## S12.7 编译与烧录顺序（顺序错了会变砖，务必照做）

### 步骤 1：先编译 App

```powershell
cd D:\STM32CubeMX-6.11.1-Win\project\Source_Study
cmake --preset Debug
cmake --build --preset Debug
arm-none-eabi-objcopy -O binary build\Debug\Source_Study.elf build\Debug\app.bin
arm-none-eabi-size build\Debug\Source_Study.elf
```

确认：`.isr_vector` 地址是 `0x08008000`（`arm-none-eabi-objdump -h build\Debug\Source_Study.elf` 查看），
且 `size` 输出里 text+data ≤ 224KB。

### 步骤 2：再编译 Bootloader

```powershell
cd D:\STM32CubeMX-6.11.1-Win\project\Bootloader_Study
cmake --preset MinSizeRel
cmake --build --preset MinSizeRel
arm-none-eabi-size build\MinSizeRel\Bootloader_Study.elf
```

### 步骤 3：第一次烧录（ST-Link，两个 elf 各烧各的地址）

```powershell
# 3.1 BL 烧到 0x08000000，只擦前 32KB，绝不整片擦除
openocd -f interface/stlink.cfg -f target/stm32f1x.cfg `
  -c "program D:/STM32CubeMX-6.11.1-Win/project/Bootloader_Study/build/MinSizeRel/Bootloader_Study.elf verify reset exit"

# 3.2 App 烧到 0x08008000（链接脚本已把地址改好，直接烧 elf 即可）
openocd -f interface/stlink.cfg -f target/stm32f1x.cfg `
  -c "program D:/STM32CubeMX-6.11.1-Win/project/Source_Study/build/Debug/Source_Study.elf verify reset exit"
```

用 STM32CubeProgrammer GUI 也可以：分别 Open 两个 elf、Download；**注意不要点"全片擦除"（Full chip erase）**。

### 步骤 4：以后的日常调试

> **只把 App 烧到 `0x08008000`，严禁整片烧到 `0x08000000` 覆盖 BL！**
> 一旦 BL 被覆盖，上电就没有引导程序了，升级功能全废（只能重新按步骤 3 补烧 BL）。

也可以不用 ST-Link，走 S12.8 的串口升级工具把新 App 传进备份区，让 BL 自己搬。

---

## S12.8 IAP 升级工具用法

工具是原工程自带的 `Source\Bootloader\tools\fw_update.py`（pyserial 实现）。
把它复制到你的工作目录，或直接用原工程那份。安装依赖：

```powershell
pip install pyserial
```

### 先看升级计划（不接硬件也能跑）

```powershell
python Bootloader\tools\fw_update.py --file D:\STM32CubeMX-6.11.1-Win\project\Source_Study\build\Debug\app.bin --dry-run
```

输出会打印：固件大小、CRC16、包数，以及 START / 第一包 DATA / END 三帧的十六进制示例，
方便你用串口助手手工发帧核对。

### 真正升级（CH340 串口）

```powershell
python Bootloader\tools\fw_update.py --port COM3 --file D:\STM32CubeMX-6.11.1-Win\project\Source_Study\build\Debug\app.bin
```

> Windows 下 `--port` 填设备管理器里的 COM 号（如 `COM3`）；Linux 才是 `/dev/ttyUSB0`。
> 可选 `--run`：END 成功后发 JUMP 让 BL 立即跳转，不等 3 秒窗口。

工具实际发送流程（与 BL 状态机一一对应）：

1. `QUERY(0x13)` → 等 `0x93` 状态帧，确认对面确实是 Bootloader。
2. `START(0x10)`：DATA = `size(u32 小端) + fw_crc(u16 小端)` → 等 ACK。
3. `DATA(0x11)`：每包 `seq(u16 小端) + payload(≤128 字节)`，seq 从 0 递增；奇数长度补 `0xFF`（F1 只能按半字写）→ 每包等 ACK。
4. `END(0x12)` → 等 ACK。BL 这时候做整包 CRC 校验、写 PENDING 标志、自动复位。
5. BL 复位后上电：重验备份区 → 擦 App → 搬运 → 回读校验 → 写 NORMAL → 跳 App。

**手工用串口助手测试的最小帧**（CRC 已算好，可直接复制；注意用 HEX 发送模式）：

| 发什么 | 期望收到 |
|---|---|
| `AA 13 00 0C 80`（QUERY） | `AA 93 0B ...` 16 字节状态帧 |
| `AA 14 00 0E B0`（JUMP） | `AA 90 01 00 70 7D`，然后立刻跳 App |
| `AA 13 00 0D 80`（CRC 故意错） | 静默无应答（坏帧丢弃） |

> 恶意/坏包测试：把 `--file` 指向一个随便生成的大文件，或在传输中人为断开串口，
> 工具会报 `升级失败: 等待 Bootloader 应答超时`，此时 App 区应完好无损（见 S12.9 验证）。

---

## S12.9 验证清单（全部打勾才算过关）

- [ ] **上电先跑 BL 再跳 App**：复位后红灯先亮（BL），约 3 秒后灯灭、LCD 出现 App 界面。
- [ ] **向量表正确**：`SCB->VTOR == 0x08008000`（调试器 Memory/寄存器窗口看）；App 的按键中断、SysTick 都正常，不 HardFault。
- [ ] **LCD / 串口功能正常**：跳到 App 后，三行读数刷新，串口 115200 每周期收到 0x01 上报帧；发查询帧 `AA 01 03 00 20 F0` 有应答。
- [ ] **参数页没丢**：断电重启后采样周期保持（参数页 `0x0807F800` 未被覆盖）。
- [ ] **发合法升级包能升级**：`fw_update.py` 全流程跑通，END 后 BL 绿灯亮一下，新 App 起来，QUERY 显示的 version 更新。
- [ ] **发坏包不擦 App**：构造 CRC 错或 seq 乱序的包，BL 回 NACK / 超时回退；重启后旧 App 照常运行（LCD/串口都对）。
- [ ] **升级中途断电能恢复**：发到一半拔电 → 再上电，BL 检测 `app_crc` 不符，从备份区自动重搬，最终 App 可用。
- [ ] **日常调试烧录正确**：App 只烧到 `0x08008000`，BL 仍能被串口 QUERY 到（说明没被覆盖）。

> 验证时建议把 BL 和 App 都留着符号 elf，跑飞了用 ST-Link 连上先看 `SCB->VTOR` 和 `0x08008000` 的前 8 字节
> （应是合法的栈顶 `0x2001xxxx` 和复位向量 `0x08008xxx`）。

---

## S12.10 常见坑（先看这里，再翻原工程）

| 现象 | 原因 / 处理 |
|---|---|
| 跳到 App 瞬间 HardFault / 直接死 | **向量表偏移忘改**：`system_stm32f1xx.c` 的 `USER_VECT_TAB_ADDRESS` 没打开，或 `VECT_TAB_OFFSET` 不是 `0x8000`；调试器看 `SCB->VTOR` 是否是 `0x08008000` |
| 跳过去后中断全乱 / 进错中断 | BL 跳转前**没关中断**（`__disable_irq()` 漏了），VTOR 与栈切换中途被中断打断；或 App 侧没重新 `HAL_Init()` 打开中断 |
| 栈顶检查总失败，BL 一直不跳 | 掩码写成了 `0x2FFF0000`，把合法栈顶 `0x20010000` 误判非法；正确是 `0x2FFE0000` |
| 升级后 CRC 永远对不上 | **CRC 字节序错**：协议规定 CRC16-MODBUS **低字节在前**；工具 `struct.pack("<IH", size, crc)` 和 BL 的 `crcLo | crcHi<<8` 必须一致 |
| Flash 写失败 / 写飞 | **页边界没对齐**：擦除地址必须是 2KB 整数倍；写入前必须 `HAL_FLASH_Unlock()`，写完 `HAL_FLASH_Lock()` |
| 固件 >128KB 时升级卡死 | `BL_FlashWrite` 的循环变量用了 `uint16_t`，在 65536 处回绕成 0 变死循环；必须用 `uint32_t i` |
| 参数页数据莫名丢失 | App 链接脚本把 FLASH 长度写成 512K，代码排到了 `0x0807F800`；或 BL 擦备份区页数算错越过 `0x08078000`。保持 224K 上限 |
| 每次上电都重新搬一遍 | 搬运成功后 `s_flag.app_crc` 没更新成 `fw_crc`；检查 `BL_BootDecision()` 情况 1 和 3 |
| 串口只收到第一字节 | `HAL_UART_RxCpltCallback()` 里忘了再次调用 `HAL_UART_Receive_IT()`；HAL 中断接收是一次性的 |
| 收几包后程序乱跳 | `s_frameNeed` / LEN 上限保护漏了，`s_frame[135]` 写越界踩坏相邻变量 |
| 坏包也把 App 擦了 | START/DATA 里误擦了 `APP_FLASH_ADDR`；记住只擦 `DL_FLASH_ADDR`（备份区） |
| App 直接烧录后 BL 消失、QUERY 无应答 | **整片烧录覆盖了 BL**：App 的 elf 被烧到 `0x08000000`；必须确认 App 链接基址 `0x08008000`，只烧 App 区 |
| BL 链接报 Flash 溢出 | BL 的 `.ld` 里 FLASH LENGTH 不是 32K，或 BL 代码真的超了；用 MinSizeRel 预设，并确认脚本改对 |
| `fw_update.py` 报 pyserial 缺失 | 执行 `pip install pyserial`；Windows COM 号写错也会打开失败 |

---

## S12.11 完成判定 + 下一步

**完成判定**：S12.9 的 8 条全部打勾，且能口头讲清三件事——
① 为什么坏包不会擦 App（收包只写备份区，校验通过才写 PENDING）；
② 为什么掉电能自恢复（`app_crc` 指纹 + 备份区好包还在）；
③ 跳转 App 前必须做哪四件事（关中断、设 VTOR、设 MSP、检查向量合法性）。

回复"下一步"，展开 **S13：全系统联调**——把 S1～S12 的 GPIO/中断/时钟树/FreeRTOS/LCD/DHT11/ADC/串口协议/Modbus/低功耗/IAP 串成一个完整项目，做最终的稳定性测试和简历答辩演练。

> 附：卡住时的逐行字典是 `Source\LEARN_Bootloader_main.md`；分区和协议速查是 `Source\Bootloader\README.md`。
> 本关只动了你自己的 `Source_Study` 和新建的 `Bootloader_Study`，原工程 `Source\` 未作任何修改。
