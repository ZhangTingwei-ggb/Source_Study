# LCD：从地址写操作到一个字符

对应当前[lcd.h](../Core/BSP/lcd.h)与[lcd.c](../Core/BSP/lcd.c)。完整代码注释为英文，本页用中文串起函数依赖。

## 1. 先分清背光与内容

PB0只控制背光。内容通过16位FSMC总线写入控制器，NE4=PG12，RS=A10=PG0，NWE=PD5，NOE=PD4。D0～D3对应PD14/15/0/1，D4～D12对应PE7～PE15，D13～D15对应PD8～PD10。

```text
LCD_ShowString -> LCD_ShowChar -> LCD_SetWindow -> LCD_WriteCmd/Data
LCD_Clear --------------------> LCD_SetWindow -> LCD_WriteData
LCD_Init -> ILI9341_Init -> backlight on -> LCD_Clear
```

## 2. 为什么结构体基址是0x7FE

16位总线的FSMC_A10对应CPU字节地址bit11，即偏移0x800。结构体中第二个16位成员在基址+2，为让它落在RS=1的位置，基址选0x800-2=0x7FE。

```c
typedef struct
{
    __IO uint16_t LCD_REG; /* Command access, RS=0. */
    __IO uint16_t LCD_RAM; /* Data access, RS=1. */
} LCD_TypeDef;
```

`LCD_REG`写命令，`LCD_RAM`写参数或像素。`__IO`表示访问具有硬件副作用，不应被当作普通可省略的RAM赋值。

## 3. 每个函数只回答一个问题

| 函数 | 回答什么 |
|---|---|
| `LCD_WriteCmd()` | 如何把一个命令送到总线 |
| `LCD_WriteData()` | 如何把一个参数/像素送到总线 |
| `LCD_SetWindow()` | 后面的像素写到哪个矩形 |
| `ILI9341_Init()` | 如何设置控制器方向、格式、电源和显示状态 |
| `LCD_Clear()` | 怎样将整个画面写成同一颜色 |
| `LCD_ShowChar()` | 怎样把24行字模逐位转成384个像素 |
| `LCD_ShowString()` | 怎样按字体宽度推进下一个字符 |

`MX_FSMC_Init()`必须先完成；否则访问外部地址可能无效或出错。屏幕初始化序列中的复位、退出睡眠延时保留，不能用“背光已经亮”代替控制器初始化。

## 4. 方向与颜色按实际模块核对

本工程保留已采用的`MADCTL=0xA8`、240×320布局和`LCD_INVERSION_ON`。换一块面板时按控制器/模块资料核对方向、BGR与反相命令，再用色块和角落文字验证。某一批模块的观察不能推导为“所有ILI9341手册都相反”。

RGB565红5位、绿6位、蓝5位。若红蓝相反先查MADCTL BGR位；若整个明暗反相再检查面板所需的0x20/0x21命令；两种问题不要混在一起。

## 5. 布局先算边界

```text
x + character_count * 16 <= LCD_W
y + 24 <= LCD_H
```

240像素宽，从x=0最多15字，从x=12最多14个完整字符。当前底层不会自动换行，也没有裁剪越界字符，调用方必须检查边界；超范围的窗口如何显示取决于控制器，不保证统一“回绕”。

读数用同宽格式或尾部补空格，避免新字符串变短后残留旧内容。`%2d`和`%-4lu`只是最小宽度，应先限制值域，再检查`snprintf`结果是否被截断。

```c
char text[16];
unsigned long bounded_count = (error_count > 9999UL) ? 9999UL : error_count;
(void)snprintf(text, sizeof(text), "E:%-4lu", bounded_count);
```

具体S5页面使用固定6字符读数、12字符状态、14字符计数。完整实现见[S5应用](../Lessons/S5/app.c)。

## 6. 按现象定位

| 现象 | 首先核对 |
|---|---|
| 背光不亮 | PB0、供电、排线、背光极性 |
| 背光亮但没有字 | FSMC先初始化、数据线/片选、LCD初始化序列 |
| 某个方向超出显示区 | MADCTL与宽高是否匹配 |
| 读数后残留字 | 新旧字符串宽度是否一致 |
| 右侧/底部异常图案 | 坐标边界、实际格式化长度、总线时序 |
| 随机噪点 | 排线接触、FSMC时序、模块电气要求 |

先跑[S3固定页面](LEARN_S3_LCD.md)，再跑[S5实时显示](LEARN_S5_三任务.md)。无需依赖工程外不存在的审计脚本；本仓库的[教程审计](../Tests/audit_tutorials.py)会检查当前固定字符串边界。
