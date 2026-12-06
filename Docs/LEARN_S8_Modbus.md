# S8　Modbus RTU 从站（单串口双协议分流）

> **依赖阶段**：S7（自定义串口协议 + CRC16）已跑通验证清单；`param_storage.h/.c`、`crc16.c` 已在工程中。
> 你的工程：`D:\STM32CubeMX-6.11.1-Win\project\Source_Study\`；
> 原工程 `Source\` 只作对照答案，**不要改原工程**。

---

## S8.0 这一关的目标

在同一个 USART1 上再跑一套 Modbus RTU 从站：

1. 7 个功能码：`0x01` 读线圈、`0x03` 读保持寄存器、`0x04` 读输入寄存器、`0x05` 写单线圈、`0x06` 写单寄存器、`0x0F` 写多线圈、`0x10` 写多寄存器；
2. 异常码 `0x01` 非法功能、`0x02` 非法地址、`0x03` 非法数据值；
3. 广播地址 `0`：**只执行写、不回任何帧**（读帧不回）；
4. CRC 错 / 地址不符：静默丢弃，连异常帧都不回；
5. **单串口分流**：`0xAA` 开头进 S7 的自定义协议状态机，其余字节用"10ms 静默"凑成 Modbus 帧，不用 TIM4；
6. **波特率统一 115200，不是文档里写的 9600**——板上只有一条 USART1，Modbus Poll 也要设 115200。

跑通后的现象：Modbus Poll（115200-8-N-1，从站地址 1）能读到传感器值、读写参数、控制两个 LED，同时 S7 的自定义协议照常工作。

---

## S8.1 硬件怎么接

和 S6/S7 一样，**零新增接线**：CH340 已在板载，PA9/PA10。

| 对象 | 接法 | 本阶段是否要动 |
|---|---|---|
| 板载 USB / CH340 | PA9(TX) / PA10(RX)，115200-8-N-1 | 已接好 |
| LED0 / LED1 | 板载 PB5 / PE5，**高电平点亮** | 不用接，Modbus 线圈直接控它们 |
| RS-485 | 本工程未做 | 不用接 |

> 如果要用真正的 RS-485 组网，需另接 MAX485 并写 DE/RE 方向切换，当前版本没实现。用 USB 直连即可验证。

---

## S8.2 CubeMX 配置

仍然**不要动 `Source_Study.ioc`**。Modbus 是纯软件状态机，不占外设。USART1/DMA 保持 S6 的手写初始化，中断优先级 6。

---

## S8.3 寄存器表与分流策略

### 寄存器映射（原工程 README 第 6 节 / Backend_Modules.md）

| 类型 | 地址 | 内容 |
|---|---|---|
| 输入寄存器（功能码 0x04，只读） | 0x0000 | 温度 ×10（int16，如 235 = 23.5℃） |
| | 0x0001 | 湿度 ×10 |
| | 0x0002 | 电压 mV（如 3300） |
| 保持寄存器（0x03/0x06/0x10，读写） | 0x0000 | 采样周期 ms（500~60000，掉电保存） |
| | 0x0001 | 设备 ID（1~254，掉电保存） |
| | 0x0002 | Modbus 从站地址（1~247，立即生效，掉电保存） |
| 线圈（0x01/0x05/0x0F） | 0x0000 | LED0（PB5） |
| | 0x0001 | LED1（PE5） |

异常应答格式：`地址 | (功能码|0x80) | 异常码 | CRC16L | CRC16H`。

真实报文例子（读输入寄存器 0~2）：

```
请求  01 04 00 00 00 03 B0 0B
应答  01 04 06 00 EB 01 C2 0C E4 E1 CF     # 235 / 450 / 3300
```

CRC 依然用 S7 的 `CRC16_Modbus`，但 Modbus **大端序**放寄存器值（高字节在前），CRC 仍是小端在前。

### 单串口分流为什么用 10ms 静默

标准 Modbus RTU 用"3.5 个字符时间"判帧边界，原工程如果用 TIM4 做超时会多占一个定时器。这里因为已经有 USART1 的 IDLE 中断和 `UartTask` 的通知机制，改为：

- 字节流里只要遇到 `0xAA` 且当前不在自定义帧中，就认为是自定义协议帧头，交给 S7 的状态机；
- 其余字节先攒进 `stage[]` 临时缓冲；
- 攒到 ≥4 字节后，`vTaskDelay(10ms)` 再看有没有新字节：**没有新字节 = 总线静默 10ms = 一帧收齐**，交给 `Modbus_Process()`；
- 还有新字节就继续攒，下一轮再等。

115200 下 10ms ≫ 3.5 字符时间（约 0.3ms），所以行为等价。

---

## S8.4 你要亲手敲的代码（完整）

### 文件 1：`Core/App/modbus_rtu.h`（整份敲）

```c
#ifndef __MODBUS_RTU_H
#define __MODBUS_RTU_H

#include "app_shared.h"

/* 轻量 Modbus RTU 从站, 文档 6.2 的寄存器映射, 不搬 FreeModbus(64KB RAM 紧张)。
 * 输入寄存器(只读): 0x0000 温度x10(int16) / 0x0001 湿度x10 / 0x0002 电压mV
 * 保持寄存器(读写): 0x0000 采样周期ms / 0x0001 设备ID / 0x0002 从站地址(掉电保存)
 * 线圈: 0x0000 LED0(PB5) / 0x0001 LED1(PE5)
 * 功能码: 0x01 读线圈 / 0x03 读保持 / 0x04 读输入 /
 *          0x05 写单线圈 / 0x06 写单寄存器 / 0x0F 写多线圈 / 0x10 写多寄存器
 * 返回 0 = 无需应答(广播或地址不符), 否则返回应答帧长度(含 CRC)。 */

uint16_t Modbus_Process( const uint8_t *req, uint16_t reqLen,
                         uint8_t *resp, uint16_t respSize );

#endif /* __MODBUS_RTU_H */
```

### 文件 2：`Core/App/modbus_rtu.c`（整份敲，448 行）

```c
#include "modbus_rtu.h"
#include "param_storage.h"
#include "crc16.h"
#include <stddef.h>

#define MB_IN_REG_N     3U
#define MB_HOLD_REG_N   3U
#define MB_COIL_N       2U

#define MB_EX_ILLEGAL_FUNC  0x01U
#define MB_EX_ILLEGAL_ADDR  0x02U
#define MB_EX_ILLEGAL_VALUE 0x03U

static void MB_PutU16BE( uint8_t *p, uint16_t v )
{
    p[ 0 ] = ( uint8_t )( v >> 8 );
    p[ 1 ] = ( uint8_t )( v & 0xFFU );
}

static uint16_t MB_GetU16BE( const uint8_t *p )
{
    return ( uint16_t )( ( ( uint16_t ) p[ 0 ] << 8 ) | p[ 1 ] );
}

/* 异常应答: 地址 + (功能码|0x80) + 异常码 + CRC */
static uint16_t MB_Exception( uint8_t addr, uint8_t func, uint8_t code,
                              uint8_t *resp )
{
    resp[ 0 ] = addr;
    resp[ 1 ] = ( uint8_t )( func | 0x80U );
    resp[ 2 ] = code;

    uint16_t crc = CRC16_Modbus( resp, 3U );
    resp[ 3 ] = ( uint8_t )( crc & 0xFFU );
    resp[ 4 ] = ( uint8_t )( crc >> 8 );

    return 5U;
}

static uint16_t MB_Finish( uint8_t *resp, uint16_t bodyLen )
{
    uint16_t crc = CRC16_Modbus( resp, bodyLen );
    resp[ bodyLen ]     = ( uint8_t )( crc & 0xFFU );
    resp[ bodyLen + 1 ] = ( uint8_t )( crc >> 8 );
    return ( uint16_t )( bodyLen + 2U );
}

/* ---- 数据源 ---- */

static int16_t MB_InReg( uint16_t addr )
{
    switch( addr )
    {
    case 0U: return g_latest.temp_x10;
    case 1U: return ( int16_t ) g_latest.humi_x10;
    case 2U: return ( int16_t ) g_latest.volt_mv;
    default: return 0;
    }
}

static uint16_t MB_HoldReg( uint16_t addr )
{
    switch( addr )
    {
    case 0U: return Param_GetPeriodMs();
    case 1U: return Param_GetDevId();
    case 2U: return Param_GetModbusAddr();
    default: return 0U;
    }
}

/* 返回 1 = 接受并落盘, 0 = 值非法 */
static int MB_WriteHoldReg( uint16_t addr, uint16_t val )
{
    switch( addr )
    {
    case 0U:
        if( val < PARAM_PERIOD_MIN_MS || val > PARAM_PERIOD_MAX_MS )
        {
            return 0;
        }
        Param_SetPeriodMs( val );
        return 1;

    case 1U:
        if( val == 0U || val > 254U )
        {
            return 0;
        }
        Param_SetDevId( ( uint8_t ) val );
        return 1;

    case 2U:
        if( val == 0U || val > 247U )
        {
            return 0;
        }
        Param_SetModbusAddr( ( uint8_t ) val );
        return 1;

    default:
        return 0;
    }
}

static int MB_CoilRead( uint16_t addr )
{
    if( addr == 0U )
    {
        return ( HAL_GPIO_ReadPin( LED0_GPIO_Port, LED0_Pin ) == GPIO_PIN_SET ) ? 1 : 0;
    }

    if( addr == 1U )
    {
        return ( HAL_GPIO_ReadPin( LED1_GPIO_Port, LED1_Pin ) == GPIO_PIN_SET ) ? 1 : 0;
    }

    return 0;
}

static void MB_CoilWrite( uint16_t addr, int on )
{
    GPIO_PinState s = on ? GPIO_PIN_SET : GPIO_PIN_RESET;

    if( addr == 0U )
    {
        HAL_GPIO_WritePin( LED0_GPIO_Port, LED0_Pin, s );
    }
    else if( addr == 1U )
    {
        HAL_GPIO_WritePin( LED1_GPIO_Port, LED1_Pin, s );
    }
}

uint16_t Modbus_Process( const uint8_t *req, uint16_t reqLen,
                         uint8_t *resp, uint16_t respSize )
{
    if( req == NULL || resp == NULL || reqLen < 4U || respSize < 8U )
    {
        return 0U;
    }

    /* CRC 先验, 错帧直接丢, 连异常都不回 */
    uint16_t want = ( uint16_t )( req[ reqLen - 2U ] |
                                 ( ( uint16_t ) req[ reqLen - 1U ] << 8 ) );

    if( CRC16_Modbus( req, ( uint16_t )( reqLen - 2U ) ) != want )
    {
        return 0U;
    }

    uint8_t  addr     = req[ 0 ];
    uint8_t  func     = req[ 1 ];
    uint8_t  own      = Param_GetModbusAddr();
    int      isBc     = ( addr == 0U );   /* 广播: 只执行写, 不回任何帧 */

    if( addr != own && !isBc )
    {
        return 0U;  /* 不是发给我的 */
    }

    uint16_t body = ( uint16_t )( reqLen - 2U );  /* 不含 CRC 的长度 */

    switch( func )
    {
    /* ---- 0x03 读保持 / 0x04 读输入 ---- */
    case 0x03U:
    case 0x04U:
    {
        if( body != 6U )
        {
            break;
        }

        uint16_t start = MB_GetU16BE( &req[ 2 ] );
        uint16_t count = MB_GetU16BE( &req[ 4 ] );
        uint16_t maxN  = ( func == 0x03U ) ? MB_HOLD_REG_N : MB_IN_REG_N;

        if( count == 0U || count > 8U || start + count > maxN )
        {
            if( !isBc )
            {
                return MB_Exception( addr, func, MB_EX_ILLEGAL_ADDR, resp );
            }
            return 0U;
        }

        if( ( uint16_t )( 3U + count * 2U ) > respSize - 2U )
        {
            return 0U;
        }

        resp[ 0 ] = addr;
        resp[ 1 ] = func;
        resp[ 2 ] = ( uint8_t )( count * 2U );

        for( uint16_t i = 0U; i < count; i++ )
        {
            uint16_t v = ( func == 0x03U ) ? MB_HoldReg( ( uint16_t )( start + i ) )
                                           : ( uint16_t ) MB_InReg( ( uint16_t )( start + i ) );
            MB_PutU16BE( &resp[ 3 + i * 2U ], v );
        }

        return MB_Finish( resp, ( uint16_t )( 3U + count * 2U ) );
    }

    /* ---- 0x06 写单个保持寄存器 ---- */
    case 0x06U:
    {
        if( body != 6U )
        {
            break;
        }

        uint16_t reg = MB_GetU16BE( &req[ 2 ] );
        uint16_t val = MB_GetU16BE( &req[ 4 ] );

        if( reg >= MB_HOLD_REG_N )
        {
            if( !isBc )
            {
                return MB_Exception( addr, func, MB_EX_ILLEGAL_ADDR, resp );
            }
            return 0U;
        }

        if( !MB_WriteHoldReg( reg, val ) )
        {
            if( !isBc )
            {
                return MB_Exception( addr, func, MB_EX_ILLEGAL_VALUE, resp );
            }
            return 0U;
        }

        if( isBc )
        {
            return 0U;
        }

        /* 写成功原帧回显 */
        for( uint16_t i = 0U; i < 6U && ( uint16_t )( i + 2U ) < respSize; i++ )
        {
            resp[ i ] = req[ i ];
        }

        return MB_Finish( resp, 6U );
    }

    /* ---- 0x10 写多个保持寄存器 ---- */
    case 0x10U:
    {
        if( body < 7U )
        {
            break;
        }

        uint16_t start = MB_GetU16BE( &req[ 2 ] );
        uint16_t count = MB_GetU16BE( &req[ 4 ] );
        uint8_t  bytes = req[ 6 ];

        if( count == 0U || count > MB_HOLD_REG_N ||
            start + count > MB_HOLD_REG_N || bytes != count * 2U ||
            body != ( uint16_t )( 7U + bytes ) )
        {
            if( !isBc )
            {
                return MB_Exception( addr, func, MB_EX_ILLEGAL_VALUE, resp );
            }
            return 0U;
        }

        for( uint16_t i = 0U; i < count; i++ )
        {
            if( !MB_WriteHoldReg( ( uint16_t )( start + i ),
                                  MB_GetU16BE( &req[ 7 + i * 2U ] ) ) )
            {
                if( !isBc )
                {
                    return MB_Exception( addr, func, MB_EX_ILLEGAL_VALUE, resp );
                }
                return 0U;
            }
        }

        if( isBc )
        {
            return 0U;
        }

        resp[ 0 ] = addr;
        resp[ 1 ] = func;
        MB_PutU16BE( &resp[ 2 ], start );
        MB_PutU16BE( &resp[ 4 ], count );

        return MB_Finish( resp, 6U );
    }

    /* ---- 0x01 读线圈 ---- */
    case 0x01U:
    {
        if( body != 6U )
        {
            break;
        }

        uint16_t start = MB_GetU16BE( &req[ 2 ] );
        uint16_t count = MB_GetU16BE( &req[ 4 ] );

        if( count == 0U || count > MB_COIL_N || start + count > MB_COIL_N )
        {
            if( !isBc )
            {
                return MB_Exception( addr, func, MB_EX_ILLEGAL_ADDR, resp );
            }
            return 0U;
        }

        uint8_t nBytes = ( uint8_t )( ( count + 7U ) / 8U );

        if( ( uint16_t )( 3U + nBytes ) > respSize - 2U )
        {
            return 0U;
        }

        resp[ 0 ] = addr;
        resp[ 1 ] = func;
        resp[ 2 ] = nBytes;

        for( uint8_t i = 0U; i < nBytes; i++ )
        {
            resp[ 3 + i ] = 0U;
        }

        for( uint16_t i = 0U; i < count; i++ )
        {
            if( MB_CoilRead( ( uint16_t )( start + i ) ) )
            {
                resp[ 3 + i / 8U ] |= ( uint8_t )( 1U << ( i % 8U ) );
            }
        }

        return MB_Finish( resp, ( uint16_t )( 3U + nBytes ) );
    }

    /* ---- 0x05 写单个线圈 ---- */
    case 0x05U:
    {
        if( body != 6U )
        {
            break;
        }

        uint16_t coil = MB_GetU16BE( &req[ 2 ] );
        uint16_t val  = MB_GetU16BE( &req[ 4 ] );

        if( coil >= MB_COIL_N )
        {
            if( !isBc )
            {
                return MB_Exception( addr, func, MB_EX_ILLEGAL_ADDR, resp );
            }
            return 0U;
        }

        if( val != 0xFF00U && val != 0x0000U )
        {
            if( !isBc )
            {
                return MB_Exception( addr, func, MB_EX_ILLEGAL_VALUE, resp );
            }
            return 0U;
        }

        MB_CoilWrite( coil, val == 0xFF00U );

        if( isBc )
        {
            return 0U;
        }

        for( uint16_t i = 0U; i < 6U && ( uint16_t )( i + 2U ) < respSize; i++ )
        {
            resp[ i ] = req[ i ];
        }

        return MB_Finish( resp, 6U );
    }

    /* ---- 0x0F 写多个线圈 ---- */
    case 0x0FU:
    {
        if( body < 7U )
        {
            break;
        }

        uint16_t start = MB_GetU16BE( &req[ 2 ] );
        uint16_t count = MB_GetU16BE( &req[ 4 ] );
        uint8_t  bytes = req[ 6 ];
        uint8_t  need  = ( uint8_t )( ( count + 7U ) / 8U );

        if( count == 0U || count > MB_COIL_N ||
            start + count > MB_COIL_N || bytes != need ||
            body != ( uint16_t )( 7U + bytes ) )
        {
            if( !isBc )
            {
                return MB_Exception( addr, func, MB_EX_ILLEGAL_VALUE, resp );
            }
            return 0U;
        }

        for( uint16_t i = 0U; i < count; i++ )
        {
            MB_CoilWrite( ( uint16_t )( start + i ),
                          ( req[ 7 + i / 8U ] >> ( i % 8U ) ) & 0x01U );
        }

        if( isBc )
        {
            return 0U;
        }

        resp[ 0 ] = addr;
        resp[ 1 ] = func;
        MB_PutU16BE( &resp[ 2 ], start );
        MB_PutU16BE( &resp[ 4 ], count );

        return MB_Finish( resp, 6U );
    }

    default:
        break;
    }

    /* 长度对不上 / 不支持的功能码 */
    if( !isBc )
    {
        uint8_t code = ( func == 0x01U || func == 0x03U || func == 0x04U ||
                         func == 0x05U || func == 0x06U ||
                         func == 0x0FU || func == 0x10U )
                       ? MB_EX_ILLEGAL_VALUE : MB_EX_ILLEGAL_FUNC;
        return MB_Exception( addr, func, code, resp );
    }

    return 0U;
}
```

**代码要点**：

- `Modbus_Process` 一进来先验 CRC（`reqLen-2` 个数据字节 + 末尾 2 字节小端 CRC），**CRC 错直接 `return 0`**，连异常帧都不发。
- 地址判断：`own = Param_GetModbusAddr()`；`addr != own && addr != 0` → 静默返回。`isBc`（地址 0）时所有"回异常"分支都被 `if (!isBc)` 包住，只执行写、不回帧。
- `MB_PutU16BE` / `MB_GetU16BE`：寄存器值是**大端**（高字节在前），和 CRC 的小端不冲突。
- 所有应答（正常/异常）最后都过 `MB_Finish` 或 `MB_Exception` 补 CRC；喂给 `CRC16_Modbus` 的范围是"不含 CRC 的应答体"。
- 非法地址 → 0x02；非法值（周期越界、线圈值不是 0xFF00/0x0000、数量不匹配等）→ 0x03；不支持功能码 → 0x01。

---

## S8.5 `main.c` 中的最终 `UartTask`（精确替换段）

> 这一版就是原工程 `main.c` 第 300～416 行的最终形态。把 S7 的 `UartTask` 整段替换掉。
> 它同时干三件事：**上报队列出帧 → 收字节分流 → Modbus 10ms 静默判帧**。

```c
#define UART_STAGE_SIZE   96U

static void UartTask( void *argument )
{
    CProto_Parser_t cproto;
    static uint8_t  stage[ UART_STAGE_SIZE ];   /* static: keep task stack small */
    static uint16_t stageLen = 0U;
    uint8_t  rx[ 64 ];
    uint8_t  tx[ 96 ];
    SensorData_t s;

    ( void ) argument;

    CProto_ParserInit( &cproto );

    for( ;; )
    {
        /* Sleep until the IDLE ISR knocks, or 20 ms timeout to drain uploads */
        ulTaskNotifyTake( pdTRUE, pdMS_TO_TICKS( 20 ) );

        /* 1) 上报: 每个采样一帧 0x01, 发完再看有没有堆积的 */
        while( xQueueReceive( q_sensor2uart, &s, 0 ) == pdPASS )
        {
            uint16_t n = CProto_BuildUpload( &s, tx, sizeof( tx ) );

            if( n > 0U )
            {
                BSP_UART_Send( tx, n );
            }
        }

        /* 2) 收字节并分流: 自定义帧逐字节喂状态机, 其余攒进 stage */
        uint16_t n = BSP_UART_ReadBytes( rx, sizeof( rx ) );

        for( uint16_t i = 0U; i < n; i++ )
        {
            uint8_t b = rx[ i ];

            if( CProto_InFrame( &cproto ) )
            {
                uint16_t rl = 0U;

                if( CProto_ParseByte( &cproto, b, tx, &rl ) && rl > 0U )
                {
                    BSP_UART_Send( tx, rl );    /* 只 0x03 查询有应答 */
                }
            }
            else if( stageLen == 0U && b == CPROTO_HEAD )
            {
                uint16_t rl = 0U;

                /* 帧头另起一帧, 不进 Modbus 暂存 */
                if( CProto_ParseByte( &cproto, b, tx, &rl ) && rl > 0U )
                {
                    BSP_UART_Send( tx, rl );
                }
            }
            else if( stageLen < UART_STAGE_SIZE )
            {
                stage[ stageLen++ ] = b;
            }
            else
            {
                stageLen = 0U;  /* 溢出: 之前攒的肯定不是合法帧, 扔掉重来 */
            }
        }

        /* 3) Modbus: 10 ms 静默 = 一帧收齐, 当帧处理 (TIM4 超时用空闲代替) */
        if( stageLen >= 4U )
        {
            vTaskDelay( pdMS_TO_TICKS( 10 ) );

            uint16_t m = BSP_UART_ReadBytes( rx, sizeof( rx ) );
            uint16_t added = 0U;

            for( uint16_t i = 0U; i < m; i++ )
            {
                uint8_t b = rx[ i ];

                if( CProto_InFrame( &cproto ) ||
                    ( stageLen == 0U && b == CPROTO_HEAD ) )
                {
                    uint16_t rl = 0U;

                    if( CProto_ParseByte( &cproto, b, tx, &rl ) && rl > 0U )
                    {
                        BSP_UART_Send( tx, rl );
                    }
                }
                else if( stageLen < UART_STAGE_SIZE )
                {
                    stage[ stageLen++ ] = b;
                    added++;
                }
                else
                {
                    stageLen = 0U;
                    added    = 1U;
                    break;
                }
            }

            if( added == 0U )
            {
                uint16_t rl = Modbus_Process( stage, stageLen, tx, sizeof( tx ) );

                if( rl > 0U )
                {
                    BSP_UART_Send( tx, rl );    /* 广播/地址不符返回 0, 不发 */
                }

                stageLen = 0U;
            }
            /* 还有新字节进来: 说明帧没收完, 下一轮循环继续等静默 */
        }
    }
}
```

### `/* USER CODE BEGIN Includes */` 里再追加一行

```c
#include "modbus_rtu.h"
```

> `stage[]` 和 `stageLen` 用 `static`：放在任务的静态存储区而不是 256 字（1KB）的任务栈上，避免栈溢出。`stageLen >= 4U` 才尝试组帧，因为最短的 Modbus 请求也有 4 字节（地址+功能码+2 字节 CRC）。

---

## S8.6 `CMakeLists.txt` 追加

在"应用层"区块追加一行（S7 已加 `custom_protocol.c`）：

```cmake
    Core/App/modbus_rtu.c
```

此时应用层区块应为：

```cmake
    # 应用层: 自定义协议 + Modbus 从站
    Core/App/custom_protocol.c
    Core/App/modbus_rtu.c
```

---

## S8.7 编译、烧录、验证清单

```powershell
cd D:\STM32CubeMX-6.11.1-Win\project\Source_Study
cmake --preset Debug
cmake --build --preset Debug
```

用 **Modbus Poll**（或任意 Modbus 主站工具）配置：串口 = CH340 的 COM 口，**115200-8-N-1**，Slave ID = **1**，RTU 模式。

1. **04 读输入寄存器**：发 `01 04 00 00 00 03 B0 0B`，应回类似
   `01 04 06 00 EB 01 C2 0C E4 E1 CF`（235 / 450 / 3300，数值随传感器变化）。
   转电位器，第三个寄存器（电压 mV）应连续变化；捂 DHT11，温度寄存器缓慢上升。

2. **03 读保持寄存器**：读 0x0000~0x0002，应看到周期（默认 2000）、设备 ID（1）、Modbus 地址（1）。

3. **06 写单寄存器**：写保持寄存器 0x0000 = 1000（0x03E8），设备采样频率变为 1 秒；写 0x0002 改从站地址后，Modbus Poll 里 Slave ID 要跟着改才连得上（立即生效）。

4. **10 写多寄存器**：一次写 0x0000 起 2 个寄存器（周期 + 设备 ID），回显 `01 10 00 00 00 02 ...`。

5. **01 读线圈**：读 0x0000 起 2 个线圈，应能读到 LED 当前状态（1=亮）。

6. **05 写单线圈**：对线圈 0 写 `FF00` → LED0 亮；写 `0000` → LED0 灭；线圈 1 控 LED1。

7. **0F 写多线圈**：一次写 2 个线圈（数据字节 `03` = 两个都开），两个 LED 都亮。

8. **异常码**：读保持寄存器 0x0005（越界），应回 `01 83 02 ...`（非法地址 0x02）；不支持的功能码如 0x02，应回 `01 82 01 ...`（非法功能 0x01）；06 写周期 = 100（越界）应回异常 0x03。

9. **广播**：地址 0 发 05 写线圈帧，LED 动作但 Modbus Poll 收不到任何应答（超时属正常）。

10. **CRC 错 / 地址不符**：把请求 CRC 改一位，或把地址改成 2，都应**静默无应答**。

11. **双协议共存**：用串口助手发 S7 的查询帧 `AA 01 03 00 20 F0`，仍应回 `AA 01 03 03 00 01 01 85 DE`；同时 Modbus Poll 照常轮询，互不干扰。

---

## S8.8 常见坑

| 现象 | 原因 / 处理 |
|---|---|
| Modbus Poll 一直超时，但自定义协议正常 | 波特率设成了 9600。**必须 115200**（板上只有一条 USART1，和自定义协议共用） |
| 改 CRC 后设备居然"回错了" | 本实现 CRC 错**静默丢弃**，不回异常帧。用示波器/串口助手确认是"完全没回"而不是回了乱码 |
| 地址改成 2 后没应答 | `addr != Param_GetModbusAddr()` 时静默丢。先查当前从站地址（03 读保持寄存器 0x0002） |
| 主站连发多帧只回第一帧 | 分流逻辑里 10ms 静默期内还来字节就继续攒；主站Poll 的"帧间隔"要 > 10ms（默认一般够） |
| 帧被拆成自定义协议处理了 | 地址恰好是 `0xAA`（170）时，第一个字节就会被误判成帧头。避开 0xAA 这个从站地址（合法范围 1~247 里删掉 170） |
| 写线圈 LED 没反应 | LED 高电平点亮；确认 PB5/PE5 的 CubeMX User Label 是 LED0/LED1，否则 `LED0_Pin` 宏不存在 |
| 改了周期重启丢失 | S9 参数模块的已知瑕疵，按 S9 常见坑修正；或参数写入被 Flash 页覆盖 |
| 一跑 Modbus 就 HardFault | 回看 S6：中断优先级必须 6；`stage[]` 用 static 别放栈上；`respSize` 传的是 `sizeof(tx)=96`，满足 `Modbus_Process` 要求的 ≥8 |
| 应答数据字节顺序反了 | 寄存器值是**大端**（`MB_PutU16BE`），CRC 是**小端在前**。两个规则别混 |
| 广播帧主站报超时 | 设计如此：地址 0 只执行不回帧，把主站的"广播后等待响应"关掉 |

---

## 完成判定 + 下一步

**完成判定**：Modbus Poll（115200-8-N-1，地址 1）能 04 读传感器、03/06/10 读写参数、01/05/0F 控 LED；异常码和广播行为正确；CRC 错/地址不符静默；同时 S7 的查询帧仍能应答；`modbus_rtu.c` 已加入 CMakeLists。

**下一步**：进入 [S9 Flash 参数掉电保存](LEARN_S9_Flash参数.md)。补齐本阶段一直在用的 `Param_*` 接口：末页 `0x0807F800` 擦页写半字、magic + CRC 坏块回退默认值，让周期/ID/从站地址真正掉电不丢（含原工程一处已知瑕疵的修正）。
