# S9　Flash 参数掉电保存

> **依赖阶段**：S8（Modbus RTU 从站）已跑通验证清单。
> 说明：S7/S8 的协议代码已经在调用本阶段的 `Param_*` 接口；按 S7 开头的提示，你很可能已经把本阶段四个 BSP 文件敲进工程了。本阶段把它们的原理讲透，并给出 main.c 里必须补的两处修改。
> 你的工程：`D:\STM32CubeMX-6.11.1-Win\project\Source_Study\`；
> 原工程 `Source\` 只作对照答案，**不要改原工程**。

---

## S9.0 这一关的目标

让三个参数真正"掉电不丢"：

- 设备 ID（默认 1）
- 采样周期（默认 2000ms，合法 500~60000ms）
- Modbus 从站地址（默认 1，合法 1~247）

手段：用 STM32F103ZET6 的 512KB Flash **最后一页**（2KB，起始地址 `0x0807F800`）存一块 `PRMT` magic + 数据 + CRC16 的参数块；上电验 magic + CRC，坏块回默认值；`Param_Set*` 系列改值时自动擦页、写回、回读校验。

> ⚠️ **重要**：原工程 `param_storage.c` 有一处已知瑕疵（结构体实际 12 字节，但只写了 8 字节，CRC 没落盘），**照原样敲会导致重启后参数丢失**。本阶段先给"与原工程一字不差"的完整代码，再在常见坑第 1 条给出三行修正。要真正通过验证清单，**必须按修正改**。这不是你的操作问题，是原工程本身的 bug。

---

## S9.1 硬件怎么接

本阶段**纯软件**，不需要任何新增接线。USB/CH340 仍用于发设置帧和 Modbus 06 帧来验证参数保持。

---

## S9.2 Flash 分区与参数布局

STM32F103ZET6：512KB Flash，页大小 2KB，地址范围 `0x08000000 ~ 0x0807FFFF`，共 256 页。

| 区域 | 地址 | 用途 |
|---|---|---|
| 程序区 | `0x08000000` 起 | 你的固件 |
| 参数页（本阶段） | **`0x0807F800`**，2KB | 最后一个页，存 8/10 字节参数块 |

参数块字段（按 `ParamFlash_t` 结构体内存布局）：

| 偏移 | 长度 | 字段 | 值 |
|---|---|---|---|
| 0 | 4 | magic | `0x50524D54`（ASCII "PRMT"，小端落在 Flash 里是 `54 4D 52 50`） |
| 4 | 1 | dev_id | 设备 ID，默认 1 |
| 5 | 1 | modbus_addr | 从站地址，默认 1 |
| 6 | 2 | period_ms | 采样周期，默认 2000（小端） |
| 8 | 2 | crc | 前 6～8 字节的 CRC16-MODBUS |

**F1 的 Flash 只能按半字（16 位）写，写之前必须整页擦除**，擦除后 Flash 内容是 `0xFF`。所以 `bsp_flash.c` 提供三个函数：擦页、按字节读、按半字写。`Param_Save()` 把结构体 memcpy 到 `uint16_t buf[]` 再调半字写。

> IAP 阶段会把 Flash 重新分区（BL / App / 备份区 / 标志页 / 参数页），参数页 `0x0807F800` 保持不变；到时候注意程序别超过分区边界。S12 会讲。

---

## S9.3 你要亲手敲的代码（完整）

### 文件 1：`Core/BSP/bsp_flash.h`（整份敲）

```c
#ifndef __BSP_FLASH_H
#define __BSP_FLASH_H

#include "main.h"

/* 参数掉电保存: 用 512KB Flash 最后一页(2KB, 起始 0x0807F800)。
 * F1 只能按半字写, 写之前整页擦。 */

#define PARAM_FLASH_ADDR        ( ( uint32_t ) 0x0807F800UL )
#define PARAM_FLASH_PAGE_SIZE   2048U

int  BSP_Flash_EraseParamPage( void );                                   /* 1=成功 */
void BSP_Flash_Read( uint32_t addr, uint8_t *dst, uint32_t len );
int  BSP_Flash_WriteHalfwords( uint32_t addr, const uint16_t *data,
                               uint32_t hwCount );                       /* 1=成功 */

#endif /* __BSP_FLASH_H */
```

### 文件 2：`Core/BSP/bsp_flash.c`（整份敲）

```c
#include "bsp_flash.h"

int BSP_Flash_EraseParamPage( void )
{
    FLASH_EraseInitTypeDef erase = { 0 };
    uint32_t               pageErr = 0U;

    HAL_FLASH_Unlock();

    erase.TypeErase   = FLASH_TYPEERASE_PAGES;
    erase.PageAddress = PARAM_FLASH_ADDR;
    erase.NbPages     = 1U;

    int ok = ( HAL_FLASHEx_Erase( &erase, &pageErr ) == HAL_OK );

    HAL_FLASH_Lock();
    return ok;
}

void BSP_Flash_Read( uint32_t addr, uint8_t *dst, uint32_t len )
{
    const uint8_t *p = ( const uint8_t * ) addr;

    for( uint32_t i = 0U; i < len; i++ )
    {
        dst[ i ] = p[ i ];
    }
}

int BSP_Flash_WriteHalfwords( uint32_t addr, const uint16_t *data, uint32_t hwCount )
{
    HAL_FLASH_Unlock();

    int ok = 1;

    for( uint32_t i = 0U; i < hwCount; i++ )
    {
        if( HAL_FLASH_Program( FLASH_TYPEPROGRAM_HALFWORD,
                               addr + i * 2U, data[ i ] ) != HAL_OK )
        {
            ok = 0;
            break;
        }
    }

    HAL_FLASH_Lock();
    return ok;
}
```

**要点**：`HAL_FLASH_Unlock()` / `HAL_FLASH_Lock()` 必须成对；擦页用 `FLASH_TYPEERASE_PAGES` + `PageAddress`（F1 按页擦，不是按扇区）；读就是直接把地址当 `const uint8_t*` 遍历，不需要解锁。

### 文件 3：`Core/BSP/param_storage.h`（整份敲）

```c
#ifndef __PARAM_STORAGE_H
#define __PARAM_STORAGE_H

#include "main.h"

/* 掉电保存三件套: 设备 ID、采样周期、Modbus 从站地址。
 * 上电读 Flash 并验 magic + CRC, 失败就用默认值。 */

#define PARAM_MAGIC                 0x50524D54UL    /* "PRMT" */
#define PARAM_DEFAULT_DEV_ID        1U
#define PARAM_DEFAULT_MODBUS_ADDR   1U
#define PARAM_DEFAULT_PERIOD_MS     2000U
#define PARAM_PERIOD_MIN_MS         500U
#define PARAM_PERIOD_MAX_MS         60000U

void     Param_Load( void );             /* main 里调一次, 调度器启动前 */
void     Param_Save( void );             /* 擦页+写+回读校验 */

uint8_t  Param_GetDevId( void );
uint8_t  Param_GetModbusAddr( void );
uint16_t Param_GetPeriodMs( void );

void Param_SetDevId( uint8_t id );       /* 自带合法性检查 + 自动落盘 */
void Param_SetModbusAddr( uint8_t addr );
void Param_SetPeriodMs( uint16_t ms );

#endif /* __PARAM_STORAGE_H */
```

### 文件 4：`Core/BSP/param_storage.c`（整份敲，原工程原样）

```c
#include "param_storage.h"
#include "bsp_flash.h"
#include "crc16.h"
#include <string.h>

/* 正好 8 字节 = 4 个半字, 直接整块写入 Flash。CRC 只算前 6 字节。 */
typedef struct
{
    uint32_t magic;
    uint8_t  dev_id;
    uint8_t  modbus_addr;
    uint16_t period_ms;
    uint16_t crc;
} ParamFlash_t;

static ParamFlash_t s_param;

static uint16_t Param_CalcCrc( const ParamFlash_t *p )
{
    return CRC16_Modbus( ( const uint8_t * ) p,
                         ( uint16_t )( sizeof( ParamFlash_t ) - 2U ) );
}

static void Param_UseDefault( void )
{
    s_param.magic       = PARAM_MAGIC;
    s_param.dev_id      = PARAM_DEFAULT_DEV_ID;
    s_param.modbus_addr = PARAM_DEFAULT_MODBUS_ADDR;
    s_param.period_ms   = PARAM_DEFAULT_PERIOD_MS;
    s_param.crc         = Param_CalcCrc( &s_param );
}

void Param_Load( void )
{
    ParamFlash_t tmp;

    BSP_Flash_Read( PARAM_FLASH_ADDR, ( uint8_t * ) &tmp, sizeof( tmp ) );

    if( tmp.magic != PARAM_MAGIC || tmp.crc != Param_CalcCrc( &tmp ) )
    {
        Param_UseDefault();   /* 空片或坏块: 用默认值, 不急着写回 */
        return;
    }

    s_param = tmp;

    /* 即使 Flash 里有值, 越界的也 clamp, 防止上位机曾经写坏 */
    if( s_param.period_ms < PARAM_PERIOD_MIN_MS ||
        s_param.period_ms > PARAM_PERIOD_MAX_MS )
    {
        s_param.period_ms = PARAM_DEFAULT_PERIOD_MS;
    }

    if( s_param.dev_id == 0U )
    {
        s_param.dev_id = PARAM_DEFAULT_DEV_ID;
    }

    if( s_param.modbus_addr == 0U || s_param.modbus_addr > 247U )
    {
        s_param.modbus_addr = PARAM_DEFAULT_MODBUS_ADDR;
    }
}

void Param_Save( void )
{
    uint16_t buf[ 4 ];

    s_param.magic = PARAM_MAGIC;
    s_param.crc   = Param_CalcCrc( &s_param );
    memcpy( buf, &s_param, sizeof( buf ) );

    if( !BSP_Flash_EraseParamPage() )
    {
        return;
    }

    if( !BSP_Flash_WriteHalfwords( PARAM_FLASH_ADDR, buf, 4U ) )
    {
        return;
    }

    /* 回读校验: 写坏了就当没写, 内存里的值照样用 */
    ParamFlash_t back;

    BSP_Flash_Read( PARAM_FLASH_ADDR, ( uint8_t * ) &back, sizeof( back ) );

    if( back.crc != s_param.crc )
    {
        /* 校验失败不处理, 下次上电 Param_Load 会回退默认值 */
    }
}

uint8_t Param_GetDevId( void )
{
    return s_param.dev_id;
}

uint8_t Param_GetModbusAddr( void )
{
    return s_param.modbus_addr;
}

uint16_t Param_GetPeriodMs( void )
{
    return s_param.period_ms;
}

void Param_SetDevId( uint8_t id )
{
    if( id == 0U )
    {
        return;
    }

    s_param.dev_id = id;
    Param_Save();
}

void Param_SetModbusAddr( uint8_t addr )
{
    if( addr == 0U || addr > 247U )
    {
        return;
    }

    s_param.modbus_addr = addr;
    Param_Save();
}

void Param_SetPeriodMs( uint16_t ms )
{
    if( ms < PARAM_PERIOD_MIN_MS || ms > PARAM_PERIOD_MAX_MS )
    {
        return;
    }

    s_param.period_ms = ms;
    Param_Save();
}
```

### ⚠️ 必须知道的瑕疵与三行修正（要真正掉电保持就照这个改）

`sizeof(ParamFlash_t)` 实际是 **12 字节**（4 字节对齐填充），而 `Param_Save()` 里的 `uint16_t buf[4]` 只有 **8 字节**：

- `memcpy(buf, &s_param, sizeof(buf))` 只拷走前 8 字节 → **crc 根本没写进 Flash**；
- `Param_CalcCrc` 用 `sizeof - 2 = 10` 字节，把 crc 字段自己也算进去了 → 自指涉，永远对不上；
- 结果：上电 `Param_Load()` 读回的 crc 是被擦成 `0xFF` 的字节，校验必然失败 → 每次都回默认值。

在你刚敲完的 `param_storage.c` 里做**这三处小改**（这是修正版，和上面原样代码不同，但注释里写清楚为什么）：

```c
/* 修正 1: CRC 只算 magic + dev_id + modbus_addr + period_ms 这 8 字节 */
static uint16_t Param_CalcCrc( const ParamFlash_t *p )
{
    return CRC16_Modbus( ( const uint8_t * ) p, 8U );
}
```

```c
/* 修正 2 + 3: buf 改成 5 个半字(10 字节), 写入个数也改成 5 */
void Param_Save( void )
{
    uint16_t buf[ 5 ];                       /* 10 字节 = magic4 + ID1 + 地址1 + 周期2 + CRC2 */

    s_param.magic = PARAM_MAGIC;
    s_param.crc   = Param_CalcCrc( &s_param );
    memcpy( buf, &s_param, 10U );            /* 含 CRC */

    if( !BSP_Flash_EraseParamPage() ) return;
    if( !BSP_Flash_WriteHalfwords( PARAM_FLASH_ADDR, buf, 5U ) ) return;

    ParamFlash_t back;
    BSP_Flash_Read( PARAM_FLASH_ADDR, ( uint8_t * ) &back, sizeof( back ) );
    if( back.crc != s_param.crc )
    {
        /* 校验失败: 下次上电 Param_Load 回默认值 */
    }
}
```

这样写进去的是 10 字节完整块（`sizeof` 剩下的 2 字节填充在 Flash 里是 `0xFF`，不参与任何校验，不影响）。magic + CRC 双校验照常工作。

---

## S9.4 `main.c` 中要修改的精确代码段

### (1) `/* USER CODE BEGIN Includes */` 里确认有（S7 时应该已加）

```c
#include "param_storage.h"
```

### (2) `/* USER CODE BEGIN 2 */` 里，在调度器启动**之前**加一行（若 S7 已加则不用重复）

```c
  Param_Load();                 /* Flash 参数 -> 内存, 坏块则默认值 */
```

完整顺序（原工程 `main.c` 第 464～467 行）：

```c
  Param_Load();                 /* Flash 参数 -> 内存, 坏块则默认值 */
  BSP_ADC_Init();               /* 电位器 ADC, 无 RTOS 调用, 调度器前可调 */
  BSP_UART_Init( UART_BAUD );   /* DMA 接收 + 空闲中断, 中断里已判调度器状态 */
  BSP_LP_Init();                /* RTC 闹钟时钟源 + EXTI17, 供采集任务进 Stop */
```

> `BSP_LP_Init()` 属于 S10（低功耗），本阶段如果还没做 S10，先不要加这一行，否则编译报未定义。

### (3) 把 S5 里 `Dht11Task` 的固定 2000ms 延时换成参数化周期

原工程 `main.c` 第 208～222 行（最终形态）：

```c
        /* 周期来自 Flash 参数, 上位机/Modbus 可改, 下次循环生效。
         * 整秒部分进 Stop + RTC 闹钟, 零头用 vTaskDelay 补
         * (F1 的 RTC 闹钟只有时/分/秒, 做不到亚秒唤醒)。 */
        uint32_t period = Param_GetPeriodMs();
        uint32_t sec    = period / 1000U;
        uint32_t rem    = period % 1000U;

        if( sec > 0U )
        {
            ( void ) BSP_LP_EnterStopSec( sec );
        }
        if( rem > 0U )
        {
            vTaskDelay( pdMS_TO_TICKS( rem ) );
        }
```

**本阶段（还没做 S10）请把 `BSP_LP_EnterStopSec(sec)` 那三行换成普通的 `vTaskDelay`**，否则编译不过：

```c
        if( sec > 0U )
        {
            vTaskDelay( pdMS_TO_TICKS( sec * 1000U ) );   /* S10 再换成 Stop + RTC 闹钟 */
        }
```

S10 完成后再把这一行换回 `( void ) BSP_LP_EnterStopSec( sec );`，其余部分不变。

> 这样改完，S7 的 0x02 设置帧和 S8 的 06/10 写周期寄存器都会调用 `Param_SetPeriodMs()` → 内存立即更新 → 下一次采样循环读到新周期，**无需重启**；重启后 `Param_Load()` 从 Flash 读回同一值（前提是做了上面的三行修正）。

---

## S9.5 `CMakeLists.txt` 追加

在"板级驱动 BSP"区块追加两行（S6 已加 `bsp_uart_dma.c`/`ring_buffer.c`，S7 已加 `crc16.c`）：

```cmake
    Core/BSP/bsp_flash.c
    Core/BSP/param_storage.c
```

最终 BSP 区块应类似：

```cmake
    # 板级驱动 BSP
    Core/BSP/lcd.c
    Core/BSP/dht11.c
    Core/BSP/bsp_adc.c
    Core/BSP/bsp_uart_dma.c
    Core/BSP/ring_buffer.c
    Core/BSP/bsp_flash.c
    Core/BSP/crc16.c
    Core/BSP/param_storage.c
```

---

## S9.6 编译、烧录、验证清单

```powershell
cd D:\STM32CubeMX-6.11.1-Win\project\Source_Study
cmake --preset Debug
cmake --build --preset Debug
```

验证顺序：

1. **默认值**：全新烧录（或先全片擦除）后上电，03 查询帧应答里的设备 ID = 1；Modbus Poll 03 读保持寄存器 0~2 应看到 `2000 / 1 / 1`。
2. **自定义协议改参数**：发 `AA 01 02 03 E8 03 01 39 4A`（周期 1000ms，ID=1），上报频率变快；断电重启后仍是 1 秒一帧。
3. **Modbus 改参数**：06 写保持寄存器 0x0000 = 0x03E8（1000ms），或 10 一次写周期 + ID；断电重启后保持。
4. **改从站地址**：06 写保持寄存器 0x0002 = 2，立刻用 Slave ID=2 才能连上；断电重启后仍是 2。
5. **坏块回默认**：用调试器或一段临时代码把 `0x0807F800` 的前 4 字节改成非 `PRMT`（比如写 `00 00 00 00`），复位后参数应回到 `1 / 2000 / 1`。
6. **越界保护**：06 写周期 = 100（<500）应回异常 0x03，且参数不变；10 写 ID=0 同样被拒。

> 第 2~4 条如果重启丢失，先回头看 S9.3 的"三行修正"是否做了——这是原工程的已知 bug，不是你敲错了。

---

## S9.7 常见坑

| 现象 | 原因 / 处理 |
|---|---|
| **改完参数重启就丢失** | **原工程已知瑕疵**：`sizeof(ParamFlash_t)=12`、`buf[4]=8`、CRC 未落盘且 CRC 计算包含自身。按 S9.3 的三行修正改：`buf[5]` + 写 5 个半字 + CRC 只算前 8 字节 |
| 擦页/写半字后程序跑飞 | Flash 操作时不能从 Flash 取指执行（会阻塞/总线冲突）。本工程在任务上下文调用、`HAL_FLASH_Unlock/Lock` 成对，属正常毫秒级阻塞；不要在高优先级中断里擦 Flash |
| 写进去读出来是 `0xFF` | 页没擦净，或地址写错（必须是 `0x0807F800`，页对齐 2048）；`BSP_Flash_WriteHalfwords` 的地址要 `+ i*2` 逐半字递增 |
| 参数页被固件覆盖 | 固件超过 510KB 时会顶到最后一页。用 `arm-none-eabi-size` 看 text+data；S12 IAP 分区后参数页固定保留 |
| `Param_Load()` 放在 `vTaskStartScheduler()` 之后 | 必须在调度器启动前调一次，否则任务可能在参数未初始化时就发帧/读周期（静态变量是 0，ID=0 会被当成"不是我的帧"） |
| 改周期后要重启才生效 | 检查 `Dht11Task` 是否真的用了 `Param_GetPeriodMs()`（S9.4 第 3 条），S5 的固定 `2000U` 必须换掉 |
| 编译报 `BSP_LP_EnterStopSec` 未定义 | S10 才有的函数。按 S9.4 说明先用 `vTaskDelay(pdMS_TO_TICKS(sec*1000U))` 占位 |
| magic 对了但 CRC 还是错 | 确认 CRC 范围只含数据 8 字节、不含 crc 自身，且用的是同一个 `CRC16_Modbus`（S7 那份） |
| 写了非法值没生效也没异常 | `Param_Set*` 自带合法性检查，非法值直接 `return` 不落盘；Modbus 侧 06/10 会回异常 0x03，自定义协议 0x02 则静默忽略 |

---

## 完成判定 + 下一步

**完成判定**：`Param_Load()` 在调度器启动前调用；`Dht11Task` 用 `Param_GetPeriodMs()` 代替固定 2000ms（S10 前用 vTaskDelay 占位）；`bsp_flash.c`、`param_storage.c` 已加入 CMakeLists；通过 S9.6 全部 6 条验证——尤其是"断电重启保持"和"破坏 magic 后回默认"两条；原工程的三行修正已落实。

**下一步**：进入 [S10 低功耗 Stop + RTC 闹钟](LEARN_S10_低功耗.md)。把采样间隔里的整秒延时换成 `BSP_LP_EnterStopSec(sec)`（本阶段留的那行 `vTaskDelay` 会被替换），闹钟经 EXTI17 唤醒后重建 72MHz 时钟，并自己用万用表测电流填表。
