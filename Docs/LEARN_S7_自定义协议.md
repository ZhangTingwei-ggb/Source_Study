# S7　自定义串口协议 + CRC16

> **依赖阶段**：S6（串口 DMA + 空闲中断 + 环形缓冲）已跑通验证清单。
> 你的工程：`D:\STM32CubeMX-6.11.1-Win\project\Source_Study\`；
> 原工程 `Source\` 只作对照答案，**不要改原工程**。

> ⚠️ **本阶段的一个依赖要先处理**：原工程的协议代码已经调用 S9 才讲的 `Param_GetDevId()` / `Param_SetDevId()` / `Param_SetPeriodMs()` / `Param_GetPeriodMs()`。
> 为了让 S7 能立刻编译通过，请**先把 S9 的 `Core/BSP/bsp_flash.h/.c` 和 `Core/BSP/param_storage.h/.c` 四个文件也敲进你的工程，并在 `main()` 的 `/* USER CODE BEGIN 2 */` 里加一行 `Param_Load();`**（具体代码见 S9 文档，本阶段不展开 Flash 原理，把它们当成"现成的参数模块"用）。
> 如果你坚持严格按 S6→S7→S8→S9 的顺序编译，也可以先写一个只返回默认值的临时桩，但 S9 会替换掉它——不如一次性敲真文件省事。

---

## S7.0 这一关的目标

把 S6 的"收到什么回什么"换成真正的业务协议：

- 上位机每周期收到一帧 **0x01 上报帧**（18 字节，3 个 float）；
- 上位机发 **0x03 查询帧**，设备回固件版本 + 设备 ID；
- 上位机发 **0x02 设置帧**（周期 + 设备 ID），设备改参数并自动落 Flash，**不回应答**；
- 所有帧用 **CRC16-MODBUS** 校验，错帧、ID 不符的帧直接丢。

跑通后的现象（README 第 5 节、第 10 节）：

```
上报  AA 01 01 0C 00 00 BC 41 00 00 34 42 33 33 53 40 D5 F9   (23.5℃ / 45.0% / 3.30V)
查询  AA 01 03 00 20 F0
应答  AA 01 03 03 00 01 01 85 DE
设置  AA 01 02 03 E8 03 01 39 4A                              (周期 1000ms, ID 1)
```

---

## S7.1 硬件怎么接

和 S6 完全一样，本阶段**不需要动硬件**：板载 CH340 ↔ PA9/PA10，115200-8-N-1，USB 线既供电又当串口。

---

## S7.2 CubeMX 配置

**仍然不要改 `Source_Study.ioc`**。USART1/DMA 依旧由 BSP 手写，中断优先级 6。本阶段新增的两个模块（`crc16.c`、`custom_protocol.c`）是纯 C 逻辑，不占任何外设，不需要 CubeMX 配置。

---

## S7.3 协议帧格式（先把这张表背下来）

```
AA | ID | CMD | LEN | DATA[LEN] | CRC16L | CRC16H
```

| 字段 | 长度 | 说明 |
|---|---|---|
| 帧头 | 1 | 固定 `0xAA` |
| ID | 1 | 设备 ID，默认 1；**不是发给我的帧静默丢弃** |
| CMD | 1 | 0x01 上报 / 0x02 设置 / 0x03 查询 |
| LEN | 1 | DATA 字节数，>32 视为非法，整帧重同步 |
| DATA | LEN | 见下表 |
| CRC16L/H | 2 | **小端**：低字节在前、高字节在后 |

**CRC 范围 = ID + CMD + LEN + DATA（不含帧头 0xAA，也不含两个 CRC 字节）**，算法 CRC16-MODBUS：多项式 `0xA001`（反转的 0x8005），初值 `0xFFFF`。

| CMD | 方向 | DATA 内容 |
|---|---|---|
| 0x01 | 上行 | 温度 float + 湿度 float + 电压 float，**各 4 字节小端**，共 12 字节；整帧 18 字节 |
| 0x02 | 下行 | 周期 u16 小端 ms（500~60000，非法值内部忽略）+ 设备 ID u8（非 0）；**无应答**，自动存 Flash |
| 0x03 | 下行 | 无 DATA（LEN=0） |
| 0x03 | 上行（应答） | 固件版本 u16 `0x0100` 小端 + 设备 ID u8，共 3 字节 |

自己验算一下查询帧：对 `01 03 00` 算 CRC 得 `0xF020`，低字节 `20` 在前、高字节 `F0` 在后，所以线上是 `AA 01 03 00 20 F0`。应答对 `01 03 03 00 01 01` 算得 `0xDE85`，所以回 `AA 01 03 03 00 01 01 85 DE`。

---

## S7.4 你要亲手敲的代码（完整）

### 文件 1：`Core/BSP/crc16.h`（整份敲）

```c
#ifndef __CRC16_H
#define __CRC16_H

#include <stdint.h>

/* CRC16-MODBUS, 多项式 0xA001(反转的0x8005), 初值 0xFFFF。
 * 自定义串口协议帧校验 + Flash 参数完整性校验共用。 */
uint16_t CRC16_Modbus( const uint8_t *data, uint16_t len );

#endif /* __CRC16_H */
```

### 文件 2：`Core/BSP/crc16.c`（整份敲）

```c
#include "crc16.h"

uint16_t CRC16_Modbus( const uint8_t *data, uint16_t len )
{
    uint16_t crc = 0xFFFFU;

    for( uint16_t i = 0U; i < len; i++ )
    {
        crc ^= data[ i ];

        for( uint8_t b = 0U; b < 8U; b++ )
        {
            if( crc & 0x0001U )
            {
                crc = ( uint16_t )( ( crc >> 1 ) ^ 0xA001U );
            }
            else
            {
                crc >>= 1;
            }
        }
    }

    return crc;
}
```

> 这是位运算版本，慢一点但只有几十字节、代码最好懂。后面 Modbus 也用它，不用再写第二份。

### 文件 3：`Core/App/custom_protocol.h`（整份敲）

```c
#ifndef __CUSTOM_PROTOCOL_H
#define __CUSTOM_PROTOCOL_H

#include "app_shared.h"

/* 自定义串口协议, 文档 6.1:
 *   帧头0xAA | 设备ID | CMD | LEN | DATA[LEN] | CRC16低 | CRC16高
 * CRC 范围: 设备ID + CMD + LEN + DATA, 算法 CRC16-MODBUS。
 *
 * CMD: 0x01 上行上报(温度float+湿度float+电压float, 小端)
 *      0x02 下行设置(周期u16小端ms + 设备ID u8, 掉电保存)
 *      0x03 下行查询(无数据) / 上行应答(固件版本u16 + 设备ID u8) */

#define CPROTO_HEAD     0xAAU
#define CPROTO_CMD_UP   0x01U
#define CPROTO_CMD_SET  0x02U
#define CPROTO_CMD_QRY  0x03U
#define CPROTO_FW_VER   0x0100U
#define CPROTO_MAX_DATA 32U

uint16_t CProto_BuildFrame( uint8_t dev, uint8_t cmd, const uint8_t *data,
                            uint8_t len, uint8_t *out, uint16_t outSize );
uint16_t CProto_BuildUpload( const SensorData_t *s, uint8_t *out, uint16_t outSize );

/* 逐字节状态机, 凑齐一帧且 CRC 通过后置应答, 返回 1 表示 resp 里有应答要发 */
typedef struct
{
    uint8_t buf[ CPROTO_MAX_DATA + 6U ];
    uint8_t idx;
    uint8_t step;
} CProto_Parser_t;

void CProto_ParserInit( CProto_Parser_t *p );
int  CProto_InFrame( const CProto_Parser_t *p );
int  CProto_ParseByte( CProto_Parser_t *p, uint8_t b,
                       uint8_t *resp, uint16_t *respLen );

#endif /* __CUSTOM_PROTOCOL_H */
```

### 文件 4：`Core/App/custom_protocol.c`（整份敲）

```c
#include "custom_protocol.h"
#include "param_storage.h"
#include "crc16.h"
#include <string.h>

enum
{
    ST_HEAD = 0U,
    ST_DEV,
    ST_CMD,
    ST_LEN,
    ST_DATA,
    ST_CRC_L,
    ST_CRC_H
};

uint16_t CProto_BuildFrame( uint8_t dev, uint8_t cmd, const uint8_t *data,
                            uint8_t len, uint8_t *out, uint16_t outSize )
{
    uint16_t total = ( uint16_t )( len + 6U );

    if( out == NULL || total > outSize )
    {
        return 0U;
    }

    out[ 0 ] = CPROTO_HEAD;
    out[ 1 ] = dev;
    out[ 2 ] = cmd;
    out[ 3 ] = len;

    if( len > 0U && data != NULL )
    {
        memcpy( &out[ 4 ], data, len );
    }

    uint16_t crc = CRC16_Modbus( &out[ 1 ], ( uint16_t )( len + 3U ) );
    out[ 4 + len ] = ( uint8_t )( crc & 0xFFU );
    out[ 5 + len ] = ( uint8_t )( crc >> 8 );

    return total;
}

uint16_t CProto_BuildUpload( const SensorData_t *s, uint8_t *out, uint16_t outSize )
{
    uint8_t  payload[ 12 ];
    float    temp = ( float ) s->temp_x10 / 10.0f;
    float    humi = ( float ) s->humi_x10 / 10.0f;
    float    volt = ( float ) s->volt_mv / 1000.0f;

    memcpy( &payload[ 0 ], &temp, 4U );
    memcpy( &payload[ 4 ], &humi, 4U );
    memcpy( &payload[ 8 ], &volt, 4U );

    return CProto_BuildFrame( Param_GetDevId(), CPROTO_CMD_UP,
                              payload, sizeof( payload ), out, outSize );
}

void CProto_ParserInit( CProto_Parser_t *p )
{
    p->idx  = 0U;
    p->step = ST_HEAD;
}

int CProto_InFrame( const CProto_Parser_t *p )
{
    return ( p->step != ST_HEAD ) ? 1 : 0;
}

/* 下行帧处理: 0x02 改参数并落盘(无应答, 上位机看下次上报), 0x03 回设备信息 */
static uint16_t CProto_HandleDown( const uint8_t *frame, uint8_t dataLen,
                                   uint8_t *resp, uint16_t respSize )
{
    uint8_t dev = frame[ 1 ];
    uint8_t cmd = frame[ 2 ];

    if( cmd == CPROTO_CMD_SET )
    {
        if( dataLen == 3U )
        {
            uint16_t period = ( uint16_t )( frame[ 4 ] |
                                            ( ( uint16_t ) frame[ 5 ] << 8 ) );
            Param_SetPeriodMs( period );   /* 非法值内部忽略, 不落盘 */
            Param_SetDevId( frame[ 6 ] );
        }

        return 0U;
    }

    if( cmd == CPROTO_CMD_QRY )
    {
        uint8_t info[ 3 ];

        info[ 0 ] = ( uint8_t )( CPROTO_FW_VER & 0xFFU );
        info[ 1 ] = ( uint8_t )( CPROTO_FW_VER >> 8 );
        info[ 2 ] = Param_GetDevId();

        return CProto_BuildFrame( dev, CPROTO_CMD_QRY, info, 3U, resp, respSize );
    }

    return 0U;  /* 0x01 下行 / 未知 CMD 直接丢 */
}

int CProto_ParseByte( CProto_Parser_t *p, uint8_t b,
                       uint8_t *resp, uint16_t *respLen )
{
    *respLen = 0U;

    switch( p->step )
    {
    case ST_HEAD:
        if( b == CPROTO_HEAD )
        {
            p->buf[ 0 ] = b;
            p->idx      = 1U;
            p->step     = ST_DEV;
        }
        break;

    case ST_DEV:
    case ST_CMD:
        p->buf[ p->idx++ ] = b;
        p->step++;
        break;

    case ST_LEN:
        if( b > CPROTO_MAX_DATA )
        {
            CProto_ParserInit( p );   /* LEN 越界, 整帧丢掉重同步 */
            break;
        }
        p->buf[ p->idx++ ] = b;
        p->step = ( b == 0U ) ? ST_CRC_L : ST_DATA;
        break;

    case ST_DATA:
        p->buf[ p->idx++ ] = b;
        if( p->idx >= ( uint8_t )( p->buf[ 3 ] + 4U ) )
        {
            p->step = ST_CRC_L;
        }
        break;

    case ST_CRC_L:
        p->buf[ p->idx++ ] = b;
        p->step = ST_CRC_H;
        break;

    case ST_CRC_H:
        p->buf[ p->idx ] = b;

        do
        {
            uint8_t  dataLen = p->buf[ 3 ];
            uint16_t want    = ( uint16_t )( p->buf[ 4 + dataLen ] |
                                            ( ( uint16_t ) b << 8 ) );

            /* 设备 ID 不对: 不是发给我的, 静默丢掉 */
            if( p->buf[ 1 ] != Param_GetDevId() )
            {
                break;
            }

            if( CRC16_Modbus( &p->buf[ 1 ], ( uint16_t )( dataLen + 3U ) ) != want )
            {
                break;  /* CRC 错直接丢 */
            }

            *respLen = CProto_HandleDown( p->buf, dataLen, resp, 96U );
        } while( 0 );

        CProto_ParserInit( p );

        return ( *respLen > 0U ) ? 1 : 0;

    default:
        CProto_ParserInit( p );
        break;
    }

    return 0;
}
```

**状态机怎么读（关键三点）**：

1. `CProto_ParseByte` 是**逐字节**喂的，每次只推进一个状态：`ST_HEAD → ST_DEV → ST_CMD → ST_LEN → (ST_DATA) → ST_CRC_L → ST_CRC_H`。`CProto_InFrame()` 只判断 `step != ST_HEAD`，用于和 Modbus 分流（S8 用）。
2. `ST_LEN` 里先拦 `LEN > 32`，直接 `CProto_ParserInit(p)` 回到头状态——这就是"越界重同步"，避免一个坏长度把状态机卡死几百字节。
3. `ST_CRC_H` 里用 `do { ... } while(0)` 包住三段检查（ID / CRC / 处理），任何一段 `break` 都只是丢帧，**最后统一 `CProto_ParserInit(p)`** 回到头状态，准备接下一帧。返回 1 仅表示 `resp` 里有需要发的应答（只有 0x03 查询会应答）。

---

## S7.5 `main.c` 中要替换的精确代码段

> 本阶段把 S6 的"回环 UartTask"整体换成下面这版。S8 还会在此基础上追加 Modbus 分流。

### (1) `/* USER CODE BEGIN Includes */` 里追加（若按开头说明已敲参数模块，`param_storage.h` 也要有）

```c
#include "crc16.h"
#include "custom_protocol.h"
#include "param_storage.h"
```

### (2) 把 S6 的 `UartTask` 函数体整段替换为（放在 `/* USER CODE BEGIN 0 */` 内）

```c
/**
  * @brief  Uart task: S7 阶段 = 0x01 上报 + 下行帧解析
  * @note   S8 会再加 Modbus 分流, 这里先只认 0xAA 开头的帧
  */
static void UartTask( void *argument )
{
    CProto_Parser_t cproto;
    uint8_t  rx[ 64 ];
    uint8_t  tx[ 96 ];
    SensorData_t s;

    ( void ) argument;

    CProto_ParserInit( &cproto );

    for( ;; )
    {
        /* 睡到 IDLE 中断来, 或 20ms 超时兜底扫一遍上报队列 */
        ulTaskNotifyTake( pdTRUE, pdMS_TO_TICKS( 20 ) );

        /* 1) 每个采样发一帧 0x01 上报帧 */
        while( xQueueReceive( q_sensor2uart, &s, 0 ) == pdPASS )
        {
            uint16_t n = CProto_BuildUpload( &s, tx, sizeof( tx ) );

            if( n > 0U )
            {
                BSP_UART_Send( tx, n );
            }
        }

        /* 2) 收字节: 0xAA 开头进自定义协议状态机; 其余字节本阶段先丢 */
        uint16_t n = BSP_UART_ReadBytes( rx, sizeof( rx ) );

        for( uint16_t i = 0U; i < n; i++ )
        {
            uint8_t b = rx[ i ];

            if( CProto_InFrame( &cproto ) || b == CPROTO_HEAD )
            {
                uint16_t rl = 0U;

                if( CProto_ParseByte( &cproto, b, tx, &rl ) && rl > 0U )
                {
                    BSP_UART_Send( tx, rl );   /* 只有 0x03 查询有应答 */
                }
            }
        }
    }
}
```

### (3) `/* USER CODE BEGIN 2 */` 里确认已有（S6 加过）

```c
  BSP_UART_Init( UART_BAUD );
```

如果为了编译提前敲了参数模块，在它前面加一行（顺序：先参数，后串口）：

```c
  Param_Load();                 /* Flash 参数 -> 内存, 坏块则默认值 */
  BSP_UART_Init( UART_BAUD );
```

---

## S7.6 `CMakeLists.txt` 追加

在"板级驱动 BSP"和"应用层"两个区块分别追加：

```cmake
    Core/BSP/crc16.c
    Core/App/custom_protocol.c
```

最终这一段应类似：

```cmake
    # 板级驱动 BSP
    Core/BSP/bsp_uart_dma.c
    Core/BSP/ring_buffer.c
    Core/BSP/crc16.c

    # 应用层: 自定义协议 + Modbus 从站
    Core/App/custom_protocol.c
```

---

## S7.7 编译、烧录、验证清单

```powershell
cd D:\STM32CubeMX-6.11.1-Win\project\Source_Study
cmake --preset Debug
cmake --build --preset Debug
```

验证（串口助手 115200-8-N-1，十六进制发送/显示）：

1. **上报**：复位后每 2 秒（默认周期）收到 18 字节帧：

   ```
   AA 01 01 0C 00 00 BC 41 00 00 34 42 33 33 53 40 D5 F9
   ```

   拆开看：`AA` 头 / `01` ID / `01` CMD / `0C` LEN=12 / 12 字节 float / `D5 F9` CRC。
   `00 00 BC 41` 是小端 float 23.5，`00 00 34 42` 是 45.0，`33 33 53 40` 是 3.3。

2. **查询**：发 `AA 01 03 00 20 F0`，应回：

   ```
   AA 01 03 03 00 01 01 85 DE
   ```

   `00 01` = 固件版本 0x0100 小端，`01` = 设备 ID。

3. **设置**：发 `AA 01 02 03 E8 03 01 39 4A`（周期 1000ms，ID=1），**不会有应答**；下一帧上报应该变成约 1 秒一次。断电重启后周期仍为 1 秒（前提是 S9 的参数模块已按说明就位并修正了 S9 常见坑里的瑕疵）。

4. **CRC 错丢弃**：把查询帧最后改成 `AA 01 03 00 21 F0`，串口助手应**收不到任何应答**。

5. **ID 过滤**：发 `AA 02 03 00 01 2B 1B`（ID=2，CRC 自己算一下），也不应答；把 ID 改回 1 又正常。

6. **LEN 越界重同步**：发一帧 `AA 01 01 40 ...`（LEN=64 > 32），状态机应立刻复位；紧接着再发正常查询帧，仍能正确应答。

---

## S7.8 常见坑

| 现象 | 原因 / 处理 |
|---|---|
| 帧尾两个字节顺序反了，CRC 永远错 | CRC 是**小端在前**：`CRC16_Modbus` 返回值 `0xF020` 要发 `20 F0`，不是 `F0 20` |
| 把 `0xAA` 也算进 CRC | CRC 范围从 ID 开始，**不含帧头**。算 `AA 01 03 00 ...` 一定会错 |
| 一帧坏数据后连续几百字节都解不出帧 | LEN 越界没有重同步。必须在 `ST_LEN` 里 `if (b > CPROTO_MAX_DATA) CProto_ParserInit(p)` |
| ID 改了之后查询没应答 | `CProto_ParseByte` 里 `if (p->buf[1] != Param_GetDevId()) break;`，不是发给当前 ID 的帧静默丢。先查 `Param_GetDevId()` 现在是多少 |
| 发 0x02 设置帧没应答以为失败 | **设计如此**：0x02 无应答，看下一帧上报频率是否变了；非法周期值（<500 或 >60000）会被内部忽略 |
| 上报帧不是 18 字节 | DATA 必须是 12 字节（3 个 float × 4），`LEN=0x0C`；float 用 `memcpy` 拷贝内存布局，小端 |
| 改了周期但重启就回到 2 秒 | S9 的 `param_storage.c` 有已知瑕疵（见 S9 常见坑），按 S9 给出的三行修正后再测 |
| 编译报 `Param_GetDevId` 未定义 | 没按文档开头说明提前敲入 `param_storage.h/.c`，或在 CMakeLists 里漏了 `param_storage.c`/`crc16.c` |
| 发了帧但设备像没收到 | 回看 S6：IDLE 中断优先级 6、`DMA_CIRCULAR`、一帧别超过 256 字节 |

---

## 完成判定 + 下一步

**完成判定**：串口助手能每周期收到 18 字节 0x01 上报帧；查询帧 `AA 01 03 00 20 F0` 能回 `AA 01 03 03 00 01 01 85 DE`；设置帧改周期生效；CRC 错和 ID 不符的帧被静默丢弃；`crc16.c`、`custom_protocol.c` 已加入 CMakeLists。

**下一步**：进入 [S8 Modbus RTU 从站](LEARN_S8_Modbus.md)。把 `UartTask` 换成最终版：以 `0xAA` 开头进自定义协议状态机，其余字节按"10ms 静默"凑成 Modbus 帧，实现寄存器表与 7 个功能码。
