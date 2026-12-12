# S4 驱动回归验证

这是维护驱动时使用的可选工具。学习 S4 时先按中文教程在板上验证；无需先理解模拟器。

测试加载实际编译出的 ARM ELF，执行 `dht11.c` / `bsp_adc.c` 的机器码，用模拟的 GPIO 波形、DWT 时间和 HAL 返回值检查成功与失败路径。它没有复制一份采样算法作为测试对象。

在配置好 ARM GCC、CMake、Ninja 的 PowerShell 中，从 `Source_Study` 运行：

```powershell
cmake --preset Debug
cmake --build --preset Debug
py -m venv .venv-s4-tests
.\.venv-s4-tests\Scripts\python.exe -m pip install -r Tests/requirements.txt
.\.venv-s4-tests\Scripts\python.exe Tests/test_s4_drivers.py
```

也可以把另一个以本项目 Debug 配置生成的 ELF 路径作为脚本第一个参数。

覆盖内容包括：

- DHT11：正常帧、合法零字节、校验失败、总线一直高/低、字节中缺少上升/下降沿、32 位计数回绕、空指针和漏初始化。
- ADC：漏初始化、空指针、初始化失败、重复初始化、只配置 ADC1、采样成功、启动/轮询/停止失败、保留首个错误、毫伏换算边界。
- 清理行为：DHT11 失败后仍退出临界区并释放总线；ADC 轮询失败后仍尝试停止，失败不覆盖旧值。

模拟器用确定性的测试时钟检查状态和算法，不模拟真实的 CPU 指令耗时、NVIC 抢占、电压、线缆和 LCD。因此测试通过后，仍需烧录并按 S4 的验证清单检查硬件。
