# S7：把字节流变成自定义协议帧

> 前置：S6 回显已验证。目标：接收查询和设置请求、构建温湿度电压上报，理解长度、状态和 CRC 的不同作用。

## 1. 本阶段先用内存参数

S7 新增完整的内存参数实现，S8 继续沿用；S9 再替换为 Flash 实现。你可以顺序学习，不需要提前抄四个还没理解的存储文件。

| 完整文件 | 手写到工程 |
|---|---|
| [crc16.h](../Lessons/S7/crc16.h)、[crc16.c](../Lessons/S7/crc16.c) | `Core/BSP/` |
| [param_storage.h](../Lessons/S7/param_storage.h)、[param_storage.c](../Lessons/S7/param_storage.c) | `Core/BSP/`，当前仅内存 |
| [custom_protocol.h](../Lessons/S7/custom_protocol.h)、[custom_protocol.c](../Lessons/S7/custom_protocol.c) | `Core/App/` |
| [uart_task.c](../Lessons/S7/uart_task.c) | 替换 `Core/App/uart_task.c` |

阶段宏改为 `STUDY_STAGE=7`，根 CMake 增加：

```cmake
target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    Core/BSP/crc16.c
    Core/BSP/param_storage.c
    Core/App/custom_protocol.c
)
```

## 2. 先分清三种字节序

```text
AA | ID | CMD | LEN | DATA[LEN] | CRC_LO | CRC_HI
```

| 字段 | 规则 |
|---|---|
| 帧头 | 固定 `0xAA` |
| ID | 1～254，默认 1 |
| CMD | 01 上报、02 设置、03 查询 |
| LEN | 仅 DATA 的长度，最大 32 |
| DATA | 按各命令定义；本协议多字节数值为小端 |
| CRC | CRC16-MODBUS，低字节先发 |

CRC 只覆盖 `ID + CMD + LEN + DATA`，不含帧头和 CRC 自身。完整长度为 `LEN + 6`。它用于检测差错，不提供身份认证。

| 命令 | DATA | 本例行为 |
|---|---|---|
| 01 上报 | 三个 32 位 float：温度、湿度、电压，共 12 字节 | 仅两种采样均有效时发送，整帧 18 字节 |
| 02 设置 | 周期 u16（ms）+ 设备 ID u8 | 整组验证，通过后一次提交；无应答 |
| 03 查询 | 请求 LEN=0；响应为版本 u16 + ID u8 | 返回 9 字节帧 |

周期范围统一为 **1000～60000ms**，默认 2000ms；下限与 DHT11 至少约 1 秒的要求一致。Modbus 地址范围 1～247，本课程为后续共享端口实验保留 `0xAA`，不接受地址 170。

## 3. 按三个小模块理解

### CRC：一段确定的字节得到一个 16 位值

`CRC16_Modbus(p_data, length)` 从 `0xFFFF` 开始，逐位右移，低位为 1 时异或反射多项式 `0xA001`。标准自检向量 `"123456789"` 应得到 `0x4B37`。

不要把“CRC 函数返回数值”与“线上发字节的顺序”混在一起。返回 `0xF020` 时，帧尾放 `20 F0`。

### 参数：先验证完整配置，再修改共享值

```c
Param_Config_t config;
Param_GetConfig(&config);
config.period_ms = 1000U;
config.device_id = 2U;
if (Param_SetConfig(&config) == 0U)
{
    /* The whole configuration was rejected. */
}
```

`Param_GetConfig()` 短暂保存/恢复 PRIMASK 来复制整组参数，调度器启动前也可调用。`Param_SetConfig()` 在更新前检查整组合法性，不会出现“周期已经改了，ID 非法却只改一半”的情况。参数只由 UART 任务修改。

当前重启回默认值是预期行为；S9 才实现掉电保持。

### 解析器：先收头，再拿长度，最后处理完整帧

`CProto_Parser_t` 保存缓冲、已收长度、预期长度。每次 `CProto_ParseByte()` 只喂一个字节：

1. 缓冲为空时只接受 `AA`。
2. 收到第 4 字节后知道 LEN；越界立即复位。
3. 收够 `LEN+6` 后校验地址、CRC 和命令长度。
4. 处理后统一复位，准备下一帧。

```c
uint16_t reply_length = CProto_ParseByte(&parser, value, response, sizeof(response));
if (reply_length != 0U)
{
    (void)BSP_UART_Send(response, reply_length);
}
```

响应缓冲容量由调用方传入，不再把某个固定大小写死在解析器内部。返回 0 可能是尚未收齐、拒绝坏帧，或成功处理了无需应答的设置帧；它不等于“所有这些情况都发生错误”。

UART 任务在字节间超过 200ms 时重置未完成帧，避免坏长度让后续查询一直卡在旧帧中。这个超时来自任务观察时间，不是硬件精密定时。

`CProto_BuildUpload()` 使用 `memcpy` 复制 float 的字节，避免把字节数组强转成未对齐的 `float *`。示例明确依赖 STM32 ARM GCC 的小端 IEEE-754 32 位 float ABI；换平台时需要重新核对序列化格式。

## 4. 验证

串口助手 115200-8N1，HEX 发送，先关闭连续发送和自动换行。

| 请求 | 期望 |
|---|---|
| `AA 01 03 00 20 F0` | `AA 01 03 03 00 01 01 85 DE` |
| 上述查询的 CRC 改一位 | 无应答 |
| LEN 大于 32，之后重新发送正常查询 | 解析器重新同步，正常查询有应答 |
| 发设置帧把周期改为 1000ms | 下一轮按新周期等待，无设置应答 |
| 设置周期小于 1000ms 或 ID=0 | 整组拒绝，参数不变 |

设置帧、上报帧的 CRC 不要凭记忆输入，可用本章 CRC 函数或 [协议回归验证](../Tests/README.md) 的已验证向量核对。温湿度取自当前真实读数，不能要求每次上报字节都等于某个固定温度示例。

- [ ] 每次有效采样生成 18 字节上报帧。
- [ ] 查询长度必须为 0，响应缓冲不足时不越界写。
- [ ] 截断帧超时后可再次查询。
- [ ] 设置改变本次内存配置；当前断电重启仍回默认值。

**自检：** LEN、CRC、设备 ID 分别挡住哪类输入？为什么 CRC 通过仍要验证命令的数据长度？完成后进入 [S8](LEARN_S8_Modbus.md)。
