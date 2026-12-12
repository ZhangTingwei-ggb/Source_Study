# S9：明确序列化格式，再保存 Flash 参数

> 前置：S8 能读写内存参数。目标：周期、设备 ID、Modbus 地址重启后保持；识别无效记录和写入失败。

## 1. 只替换实现，接口不变

继续使用 S7 的 [param_storage.h](../Lessons/S7/param_storage.h)，用 [S9 param_storage.c](../Lessons/S9/param_storage.c) 替换 `Core/BSP/param_storage.c`；新增 [bsp_flash.h](../Lessons/S9/bsp_flash.h)、[bsp_flash.c](../Lessons/S9/bsp_flash.c)。不要把两份同名实现一起编译。

阶段宏改为 9，CMake 添加 `Core/BSP/bsp_flash.c`。共享 `app.c` 已在任务启动前调用 `Param_Load()`，周期从 `Param_GetPeriodMs()` 读取，不需要再改任务名或粘贴另一段采样循环。

## 2. 先给参数页留出空间

STM32F103ZET6 的 Flash 为 512KB，页大小 2KB。最后一页地址 `0x0807F800`，专门保存参数。S9～S11 的普通固件链接脚本改为：

```ld
FLASH (rx) : ORIGIN = 0x08000000, LENGTH = 510K
```

RAM 和其他段保持原有定义。这样程序过大时链接器会报错，避免代码排进参数页。S12 再把 App 移到 `0x08008000`、长度 224KB。

## 3. 固定十个字节，不保存结构体的偶然布局

| 偏移 | 长度 | 内容 |
|---|---|---|
| 0 | 4 | ASCII 字节 `50 52 4D 54`，即 PRMT |
| 4 | 1 | 设备 ID |
| 5 | 1 | Modbus 地址 |
| 6 | 2 | 周期，小端 |
| 8 | 2 | 前 8 字节的 CRC16，小端 |

`Param_Encode()` 逐字段写入 10 字节数组，`Param_Decode()` 按相同规则读取。无需依赖 `sizeof(结构体)` 的填充，也不会把 CRC 自己纳入 CRC 计算。

旧原工程曾只写 8 字节并错误计算结构体 CRC。这里直接提供完整修正版，不再先让你抄一份错误代码再追加三行补丁。

## 4. 读懂四个动作

### `Param_Load()`：先准备默认值，再尝试恢复

默认周期 2000ms、两个地址都是 1。只有 magic、CRC、参数范围全部通过才采用 Flash 记录；空白页和损坏记录回默认。回默认时不立即擦写，避免每次启动消耗擦写寿命。

### `Param_SetConfig()`：验证、存储、回读，再发布

```text
validate complete configuration
    -> compare with current values
    -> encode 10 bytes
    -> erase one page
    -> program five halfwords
    -> compare all readback bytes
    -> publish the new RAM configuration
```

值没有变化就不擦写。任一步失败返回 0，运行中的 RAM 配置保持旧值，Modbus 可返回异常 04；自定义设置帧本来没有应答，需要随后查询或读寄存器确认。

所有参数修改由 UART 任务执行；采样任务只读。发布和读取配置用很短的临界保护，Flash HAL 调用不放进关中断区，否则超时所需的 HAL 时基可能无法前进。

### Flash HAL：解锁、操作、重新上锁

F1 编程单位为半字 16 位，地址须偶数，擦除须页对齐。底层函数限制写入范围为参数页，防止坏地址擦掉程序。解锁和重新上锁都检查状态。

同一 Flash 阵列擦写期间，CPU 从 Flash 取指会停顿；这不等于必须把所有 HAL Flash 函数搬到 RAM 才能使用。但停顿会影响实时接收，PC 在修改参数后应等待响应/回读，再发下一个请求。

### 掉电边界：单页记录不是事务存储

这个版本能识别损坏并回默认，**不能保证擦页过程中掉电仍保住上一次自定义值**。擦除后新记录尚未写完时掉电，旧记录已不存在。需要更强保证时使用两页交替、序号、完整记录校验和最后写入的提交标记，再讨论磨损均衡。

本版 PRMT 字节布局与旧结构体镜像格式不同，旧记录会回默认，这是格式迁移的结果。升级既有设备时应专门设计版本字段和迁移函数。

## 5. 验证

- [ ] 构建链接区为 510KB，参数页不属于代码段。
- [ ] 设置周期 1500ms、设备 ID=2，读回后重启，仍为新值。
- [ ] 修改 Modbus 地址后，主站随即改用新地址。
- [ ] 修改整组参数时只执行一次擦页，而不是每个字段擦一次。
- [ ] 模拟坏 CRC，`Param_Load()` 回默认；不要为验证随意整片擦除程序。
- [ ] 写失败不发布新的 RAM 值；重复写相同配置不擦页。

**自检：** 为什么 CRC 范围是 8 字节而记录是 10 字节？为什么单页回读通过仍不等于掉电事务保证？完成后进入 [S10](LEARN_S10_低功耗.md)。
