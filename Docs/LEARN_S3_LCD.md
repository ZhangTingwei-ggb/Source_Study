# S3　LCD / FSMC 静态显示

> 当前 S4 版本由 `App_LcdTask()` 先调用 `LCD_Init()`，再绘制固定页面；在传感器教程中验证采样时，屏幕占位符保持不变是正常行为。新旧任务命名及阅读顺序见 [S1～S4 学习路线](LEARN_S1-S4_学习路线.md)。

> **依赖阶段**：S0（工具链）+ S1（最小系统、72MHz、TIM1 时基、PB0 背光）已完成；**建议先做 S2（FreeRTOS 三任务骨架）**，本阶段的临时测试代码要放进任务或 `main()`，有任务结构会更顺。
> **目标**：让 2.8 寸 ILI9341 屏亮起来，显示静态标题和固定标签；理解"写一个内存地址就是在写屏幕"这件事。
> **对照答案**：原工程 `Source/Core/BSP/lcd.h`、`lcd.c`、`lcdfont.h`，以及 `Source/Docs/LCD_Guide.md`（只读，不要改原工程）。

---

## S3.0 这一关要破除的一个误解

很多初学者看到 `PB0` 这根线，会以为"一个 PB0 就控制了 LCD"。**不对。**

- **PB0 只控制背光**（LCD_BL，高电平点亮），它跟画面内容没有任何关系。
- **真正的数据通道是 FSMC**：逻辑数据线 D0～D15 分布在 GPIOD/GPIOE，不等于物理引脚 PD0～PD15 连续排列。片选 `PG12(FSMC_NE4)`、寄存器选择 `PG0(FSMC_A10)`、写信号 `PD5(FSMC_NWE)`、读信号 `PD4(FSMC_NOE)`。

把 PB0 拉高，屏只是"亮"；如果 FSMC 没配好，你看到的是**亮着的白屏或黑屏**，没有任何文字。反过来，屏不亮先查 PB0 和排线，屏亮但没图像查 FSMC 和初始化顺序。

---

## S3.1 硬件接线（逐线说明）

2.8 寸 ILI9341 模块带排线，直接插精英板 V2 板载的 FSMC 座：

| 屏信号 | 接到 MCU | CubeMX 里的名字 | 作用 |
|---|---|---|---|
| D0～D3 | PD14、PD15、PD0、PD1 | FSMC_D0～FSMC_D3 | 数据低 4 位 |
| D4～D12 | PE7～PE15 | FSMC_D4～FSMC_D12 | 数据中间 9 位 |
| D13～D15 | PD8～PD10 | FSMC_D13～FSMC_D15 | 数据高 3 位 |
| CS | PG12 | **FSMC_NE4**（Bank4 片选） | 低电平选中这块屏 |
| RS | PG0 | **FSMC_A10** | **0 = 写命令，1 = 写数据** |
| WR | PD5 | FSMC_NWE | 写 strobe |
| RD | PD4 | FSMC_NOE | 读 strobe（本驱动只写不读，但线要接） |
| BLK / 背光 | PB0 | GPIO_Output（label `LCD_BL`） | **高电平亮**，由 `LCD_Init()` 打开 |
| VCC / GND | 板载 3.3V / GND | — | 模块供电 |

> 关键在 RS=PG0=A10：屏内部只有两个"寄存器"——命令寄存器和数据寄存器，靠地址线 A10 的电平区分。这就是后面 `0x7FE` 那个魔数的来源（见 S3.3）。

---

## S3.2 CubeMX 配置（FSMC NORSRAM Bank4）

打开你的 `Source_Study.ioc`（从 S1 接着改），在 **Pinout & Configuration → Connectivity → FSMC** 里：

1. 勾选 **NORSRAM / SRAM** 模式。
2. `NORSRAM Bank4`（对应 NE4 = PG12）打勾。
3. Bank4 参数页：
   - `Memory type` = **SRAM**
   - `Memory data width` = **16 bits**
   - `Address setup time (ADDSET)` = **2**
   - `Data setup time (DATASET)` = **4**
   - `Access mode` = **A**
   - 其余保持默认（Burst = Disable、Write operation = Enable、Wait signal = Disable）。
4. 确认 CubeMX 自动生成的 `MX_FSMC_Init()` 里包含：
   ```c
   hsram1.Init.NSBank = FSMC_NORSRAM_BANK4;
   hsram1.Init.MemoryType = FSMC_MEMORY_TYPE_SRAM;
   hsram1.Init.MemoryDataWidth = FSMC_NORSRAM_MEM_BUS_WIDTH_16;
   Timing.AddressSetupTime = 2;
   Timing.DataSetupTime = 4;
   Timing.AccessMode = FSMC_ACCESS_MODE_A;
   __HAL_AFIO_FSMCNADV_DISCONNECTED();
   ```
   `__HAL_AFIO_FSMCNADV_DISCONNECTED()` 把 NADV 引脚让出来，必须保留；漏了会导致地址线错位。
5. **不要手动改 GPIO**：`PG0 / PG12 / PD4 / PD5 / PD0~PD15` 会被 CubeMX 自动配成 FSMC 复用功能（在 `HAL_FSMC_MspInit` 里），在 GPIO 面板里手动改成 `GPIO_Output` 反而会坏。
6. `PB0` 保持 S1 的 `GPIO_Output`、No pull、User Label = `LCD_BL`；它不归 FSMC 管。
7. 重新 **GENERATE CODE**，确认 `main.c` 中 `MX_GPIO_Init()` 之后自动多了一行 `MX_FSMC_Init();` 及其声明。**这一步由 CubeMX 完成，不要自己补写。**

> S1 的 TIM1 时基、EXTI 优先级 6 全部保留，不要因为加了 FSMC 就改回去。

---

## S3.3 先看懂 `0x7FE`（不然以后白屏不知道查哪）

屏挂在 FSMC Bank1/sector4，基址 `0x6C000000`。RS 接在 A10 上：

- A10 = 0 → 接下来写的是**命令**
- A10 = 1 → 接下来写的是**数据**

16 位总线模式下 FSMC 内部地址右移一位：`HADDR[25:1] → FSMC_A[24:0]`，所以 `FSMC_A10` 对应 **HADDR 的 bit11**，即字节偏移 `1<<11 = 0x800`。

代码用一个两成员的结构体表示两个寄存器：

```
&LCD->LCD_REG = 0x6C000000 | 0x7FE + 0  → bit11 = 0 → 命令
&LCD->LCD_RAM = 0x6C000000 | 0x7FE + 2  → bit11 = 1 → 数据
```

结构体里 `LCD_RAM` 的偏移是 2，要让它的地址带上 bit11，结构体基址就必须是 `0x800 - 2 = 0x7FE`。于是：

```c
LCD->LCD_REG = 0x2A;   /* Memory-mapped write with RS=0: send a command. */
LCD->LCD_RAM = 0x55;   /* RS=1: send a parameter or pixel. */
```

**如果你把 RS 接到了别的地址线（不是 A10），这个魔数必须重算**，否则命令和数据全写错地方，表现就是白屏或花屏。

---

## S3.4 你要亲手敲的代码（完整）

> 在 `Source_Study/Core/BSP/` 下新建两个文件，照下面的代码块整份敲。
> `lcdfont.h` 是**纯字库数据表**（约 110 行），**从原工程 `Source/Core/BSP/lcdfont.h` 复制到 `Source_Study/Core/BSP/lcdfont.h`，不要手敲**——它是生成出来的点阵数据，手敲没有任何学习价值还容易错一个字节。
> 字库结构只需知道：`FONT_W=16`、`FONT_H=24`，`ascii_16x24[][48]` 覆盖 ASCII `0x20~0x7E`，每个字符 24 行、每行 2 字节、**MSB 是最左边的像素**。

### 文件 1：`Core/BSP/lcd.h`（整份敲）

```c
#ifndef SOURCE_STUDY_LCD_H
#define SOURCE_STUDY_LCD_H

#include "main.h"

/* 2.8" ILI9341 panel on the FSMC bus.
 *
 * This driver does three things and nothing else:
 *   LCD_Init()        bring the panel up and clear it
 *   LCD_Clear()       fill the screen with one colour
 *   LCD_ShowString()  draw text
 *
 * Everything a screen normally needs beyond that - panels, boxes, dividers,
 * a second font size - can be built from those. Keeping the driver this small
 * means there is only one thing to understand: how a colour reaches a pixel.
 */

/* ---------------------------------------------------------------------------
 * Panel geometry
 * ---------------------------------------------------------------------------
 * MADCTL (0x36) decides how the frame memory is mapped onto the glass.
 * Measured on THIS board (2026-09-12) - note that MV comes out the opposite
 * way round from a plain ILI9341 datasheet reading:
 *
 *     0xA8 -> 240 x 320, upright        <- this one
 *     0x68 -> 240 x 320, upside down
 *     0xC8 -> 320 x 240
 *     0x08 -> 320 x 240, upside down
 *
 * If you switch to the 0xC8 / 0x08 pair, swap LCD_W and LCD_H as well.
 * ------------------------------------------------------------------------- */
#define LCD_MADCTL      0xA8U
#define LCD_W           240
#define LCD_H           320

/* ---------------------------------------------------------------------------
 * Panel colour polarity
 * ---------------------------------------------------------------------------
 * This panel is normally-white, so without the right setting the controller
 * maps 0x0000 to WHITE and every colour comes out inverted - a dark theme
 * turns into black text on a white page.
 *
 * Test: fill the screen with 0x0000. White means the inversion is needed,
 * black means it is not. Measured here: white, so LCD_INVERSION_ON.
 * ------------------------------------------------------------------------- */
#define LCD_INVERSION_OFF   0x20U
#define LCD_INVERSION_ON    0x21U
#define LCD_INVERSION       LCD_INVERSION_ON

/* ---------------------------------------------------------------------------
 * FSMC address decoding - why the magic 0x7FE?
 * ---------------------------------------------------------------------------
 * The panel is wired to FSMC Bank1 / sector4, base 0x6C000000. Address line
 * A10 (PG0) is the RS (register select) line:
 *
 *     A10 = 0 -> the write goes to the command register
 *     A10 = 1 -> the write goes to the data register
 *
 * In 16-bit bus mode the FSMC shifts HADDR right by one, so FSMC_A10 is
 * HADDR bit 11, i.e. byte offset 0x800. LCD_RAM sits at struct offset 2, so
 * for it to have bit 11 set the struct base must be 0x800 - 2 = 0x7FE:
 *
 *     &LCD->LCD_REG = 0x6C000000 | 0x7FE + 0 -> bit 11 = 0 -> command
 *     &LCD->LCD_RAM = 0x6C000000 | 0x7FE + 2 -> bit 11 = 1 -> data
 * ------------------------------------------------------------------------- */
#define LCD_BASE    ( ( uint32_t ) ( 0x6C000000UL | 0x000007FEUL ) )

typedef struct
{
    __IO uint16_t LCD_REG;      /* write command */
    __IO uint16_t LCD_RAM;      /* write data    */
} LCD_TypeDef;

#define LCD         ( ( LCD_TypeDef * ) LCD_BASE )

/* Backlight: PB0, high = on. Pin definitions come from main.h. */

/* ---------------------------------------------------------------------------
 * Colours, RGB565
 * ---------------------------------------------------------------------------
 *   bit15..11 = red (5), bit10..5 = green (6), bit4..0 = blue (5)
 *   r5 = round( R * 31 / 255 ), g6 = round( G * 63 / 255 ), b5 = round( B * 31 / 255 )
 *
 * The source colour is written next to each value so the theme can be re-tuned
 * without guessing how the channels were squeezed into 565.
 * ------------------------------------------------------------------------- */
#define LCD_COLOR_BG        0x0000      /* #000000  page background          */
#define LCD_COLOR_TEXT      0xE77E      /* #E6EDF3  headings, normal text    */
#define LCD_COLOR_LABEL     0x8CB3      /* #8B949E  captions, secondary text */
#define LCD_COLOR_TEMP      0xFD8A      /* #FFB454  temperature reading      */
#define LCD_COLOR_HUMI      0x5F38      /* #5EE6C4  humidity reading         */
#define LCD_COLOR_OK        0x6E6F      /* #6FCF7F  status: healthy          */
#define LCD_COLOR_WARN      0xE588      /* #E3B341  status: waiting          */
#define LCD_COLOR_ERR       0xEB8E      /* #F07070  status: sensor missing   */

/* Bring the panel up and clear it to LCD_COLOR_BG.
 * MX_FSMC_Init() must already have run. */
void LCD_Init( void );

/* Fill the whole screen with one colour. */
void LCD_Clear( uint16_t color );

/* Draw a string at (x, y) with the top-left corner of the first character.
 * The 16x24 font covers ASCII 0x20..0x7E; anything else is drawn as '?'.
 * Characters are written onto LCD_COLOR_BG, so text always erases whatever
 * was underneath it - just make sure a redrawn string is not shorter than the
 * one it replaces, or pad it with trailing spaces. */
void LCD_ShowString( uint16_t x, uint16_t y, const char *str, uint16_t color );

#endif /* SOURCE_STUDY_LCD_H */
```

### 文件 2：`Core/BSP/lcd.c`（整份敲）

```c
#include "lcd.h"
#include "lcdfont.h"

/* ---------------------------------------------------------------------------
 * The two addresses the panel exposes on the bus
 * ---------------------------------------------------------------------------
 * Writing LCD_REG sends a command, writing LCD_RAM pushes one parameter or one
 * pixel. Which one you hit is decided purely by address bit 11 (see lcd.h), so
 * these two functions are the whole hardware interface.
 * ------------------------------------------------------------------------- */
static void LCD_WriteCmd( uint16_t cmd )
{
    LCD->LCD_REG = cmd;
}

static void LCD_WriteData( uint16_t data )
{
    LCD->LCD_RAM = data;
}

/* ---------------------------------------------------------------------------
 * Open a rectangle
 * ---------------------------------------------------------------------------
 * 0x2A sets the column range, 0x2B the page range, and 0x2C says "every write
 * from now on is a pixel". The controller then walks the rectangle by itself,
 * so a whole area is filled without ever sending a coordinate again.
 * ------------------------------------------------------------------------- */
static void LCD_SetWindow( uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1 )
{
    LCD_WriteCmd( 0x2A );                       /* column address set */
    LCD_WriteData( x0 >> 8 ); LCD_WriteData( x0 & 0xFF );
    LCD_WriteData( x1 >> 8 ); LCD_WriteData( x1 & 0xFF );

    LCD_WriteCmd( 0x2B );                       /* page address set */
    LCD_WriteData( y0 >> 8 ); LCD_WriteData( y0 & 0xFF );
    LCD_WriteData( y1 >> 8 ); LCD_WriteData( y1 & 0xFF );

    LCD_WriteCmd( 0x2C );                       /* memory write */
}

/* ---------------------------------------------------------------------------
 * Panel configuration
 * ---------------------------------------------------------------------------
 * Almost all of this is the vendor's magic numbers; there is nothing to
 * understand and no reason to touch it. Only three settings matter, and all
 * three come from lcd.h:
 *
 *   0x36 MADCTL      orientation and RGB order
 *   0x3A COLMOD      0x55 = 16 bits per pixel, matching the FSMC bus
 *   0x20 / 0x21      colour polarity of the panel
 * ------------------------------------------------------------------------- */
static void ILI9341_Init( void )
{
    LCD_WriteCmd( 0x01 );                       /* software reset */
    HAL_Delay( 120 );

    LCD_WriteCmd( 0xCF );
    LCD_WriteData( 0x00 ); LCD_WriteData( 0xC1 ); LCD_WriteData( 0x30 );

    LCD_WriteCmd( 0xED );
    LCD_WriteData( 0x64 ); LCD_WriteData( 0x03 ); LCD_WriteData( 0x12 ); LCD_WriteData( 0x81 );

    LCD_WriteCmd( 0xE8 );
    LCD_WriteData( 0x85 ); LCD_WriteData( 0x00 ); LCD_WriteData( 0x78 );

    LCD_WriteCmd( 0xCB );
    LCD_WriteData( 0x39 ); LCD_WriteData( 0x2C ); LCD_WriteData( 0x00 );
    LCD_WriteData( 0x34 ); LCD_WriteData( 0x02 );

    LCD_WriteCmd( 0xF7 );
    LCD_WriteData( 0x20 );

    LCD_WriteCmd( 0xEA );
    LCD_WriteData( 0x00 ); LCD_WriteData( 0x00 );

    LCD_WriteCmd( 0xC0 );                       /* power control 1 */
    LCD_WriteData( 0x1B );

    LCD_WriteCmd( 0xC1 );                       /* power control 2 */
    LCD_WriteData( 0x01 );

    LCD_WriteCmd( 0xC5 );                       /* VCOM control 1 */
    LCD_WriteData( 0x30 ); LCD_WriteData( 0x30 );

    LCD_WriteCmd( 0xC7 );                       /* VCOM control 2 */
    LCD_WriteData( 0xB7 );

    LCD_WriteCmd( 0x36 );                       /* orientation, see lcd.h */
    LCD_WriteData( LCD_MADCTL );

    LCD_WriteCmd( 0x3A );                       /* pixel format */
    LCD_WriteData( 0x55 );                      /* 16 bit / pixel */

    LCD_WriteCmd( LCD_INVERSION );              /* colour polarity, see lcd.h */

    LCD_WriteCmd( 0xB1 );                       /* frame rate */
    LCD_WriteData( 0x00 ); LCD_WriteData( 0x1B );

    LCD_WriteCmd( 0xB6 );                       /* display function */
    LCD_WriteData( 0x0A ); LCD_WriteData( 0xA2 );

    LCD_WriteCmd( 0xF2 );                       /* 3 gamma function */
    LCD_WriteData( 0x00 );

    LCD_WriteCmd( 0x26 );                       /* gamma curve */
    LCD_WriteData( 0x01 );

    LCD_WriteCmd( 0xE0 );                       /* positive gamma */
    LCD_WriteData( 0x0F ); LCD_WriteData( 0x31 ); LCD_WriteData( 0x2B ); LCD_WriteData( 0x0C );
    LCD_WriteData( 0x0E ); LCD_WriteData( 0x08 ); LCD_WriteData( 0x4E ); LCD_WriteData( 0xF1 );
    LCD_WriteData( 0x37 ); LCD_WriteData( 0x07 ); LCD_WriteData( 0x10 ); LCD_WriteData( 0x03 );
    LCD_WriteData( 0x0E ); LCD_WriteData( 0x09 ); LCD_WriteData( 0x00 );

    LCD_WriteCmd( 0xE1 );                       /* negative gamma */
    LCD_WriteData( 0x00 ); LCD_WriteData( 0x0E ); LCD_WriteData( 0x14 ); LCD_WriteData( 0x03 );
    LCD_WriteData( 0x11 ); LCD_WriteData( 0x07 ); LCD_WriteData( 0x31 ); LCD_WriteData( 0xC1 );
    LCD_WriteData( 0x48 ); LCD_WriteData( 0x08 ); LCD_WriteData( 0x0F ); LCD_WriteData( 0x0C );
    LCD_WriteData( 0x31 ); LCD_WriteData( 0x36 ); LCD_WriteData( 0x0F );

    LCD_WriteCmd( 0x11 );                       /* sleep out */
    HAL_Delay( 120 );                           /* wait for the charge pump */

    LCD_WriteCmd( 0x29 );                       /* display on */
}

/* ---------------------------------------------------------------------------
 * Public API
 * ------------------------------------------------------------------------- */

void LCD_Init( void )
{
    ILI9341_Init();

    HAL_GPIO_WritePin( LCD_BL_GPIO_Port, LCD_BL_Pin, GPIO_PIN_SET );

    LCD_Clear( LCD_COLOR_BG );
}

void LCD_Clear( uint16_t color )
{
    LCD_SetWindow( 0, 0, LCD_W - 1, LCD_H - 1 );

    for( uint32_t i = 0; i < ( ( uint32_t ) LCD_W * LCD_H ); i++ )
    {
        LCD_WriteData( color );
    }
}

/* ---------------------------------------------------------------------------
 * One character
 * ---------------------------------------------------------------------------
 * The font stores each glyph as 24 rows of 2 bytes = 16 bits, with the MSB
 * being the leftmost pixel. So a row is decoded by testing one bit at a time:
 * bit set -> ink, bit clear -> background.
 * ------------------------------------------------------------------------- */
static void LCD_ShowChar( uint16_t x, uint16_t y, char ch, uint16_t color )
{
    if( ch < 0x20 || ch > 0x7E )
    {
        ch = '?';
    }

    const uint8_t *p = ascii_16x24[ ( uint8_t ) ch - 0x20 ];

    /* One window per character, then stream its 16 x 24 pixels into it */
    LCD_SetWindow( x, y, x + FONT_W - 1U, y + FONT_H - 1U );

    for( uint8_t row = 0; row < FONT_H; row++ )
    {
        uint16_t bits = ( ( uint16_t ) p[ row * 2 ] << 8 ) | p[ row * 2 + 1 ];

        for( uint8_t col = 0; col < FONT_W; col++ )
        {
            LCD_WriteData( ( bits & ( 0x8000U >> col ) ) ? color : LCD_COLOR_BG );
        }
    }
}

void LCD_ShowString( uint16_t x, uint16_t y, const char *str, uint16_t color )
{
    while( *str )
    {
        LCD_ShowChar( x, y, *str, color );
        x += FONT_W;
        str++;
    }
}
```

### 文件 3：`Core/BSP/lcdfont.h`（**复制，不手敲**）

```text
从  Source/Core/BSP/lcdfont.h
复制到 Source_Study/Core/BSP/lcdfont.h
```

只需确认文件里有 `FONT_W 16`、`FONT_H 24`、`FONT_SIZE (FONT_H*2)` 和 `ascii_16x24[][FONT_SIZE]` 这张表即可。它不含任何逻辑，改一个字节就是一个字模缺一笔，不值得手敲。

---

## S3.5 往根 `CMakeLists.txt` 追加

**如果 S2 已经建好了 `target_sources(...)` 和 `target_include_directories(...)`**（原工程就是这种结构），往里加两行：

```cmake
# Append to target_sources(${CMAKE_PROJECT_NAME} PRIVATE ...).
    Core/BSP/lcd.c

# Append to target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE ...).
    Core/BSP                                      # lcd.h / lcdfont.h / dht11.h ...
```

**如果还是 S1 那份精简版 CMakeLists**（没有任何 `target_sources`），就在 `add_subdirectory(cmake/stm32cubemx)` 之后、`target_link_libraries(...)` 之前整段加上：

```cmake
# S3: LCD driver.
target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    Core/BSP/lcd.c
)
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
    Core/BSP
)
```

> 以后 S4 会继续往同一处追加 `dht11.c`、`bsp_adc.c`；`Core/BSP` 这条 include 路径加一次就够。

---

## S3.6 临时测试代码（本阶段只需要这一段）

在 `main()` 里、`MX_FSMC_Init()` 之后、`vTaskStartScheduler()` 之前（或者放进 S2 的某个任务体里）临时加：

```c
LCD_Init();   /* Call after MX_FSMC_Init(); enables the backlight and clears the panel. */

LCD_ShowString( 12,   8, "DHT11 MONITOR", LCD_COLOR_TEXT );
LCD_ShowString( 12,  44, "Temperature",   LCD_COLOR_LABEL );
LCD_ShowString( 12,  72, "--.- C",        LCD_COLOR_TEMP );
LCD_ShowString( 12, 108, "Humidity",      LCD_COLOR_LABEL );
LCD_ShowString( 12, 136, "--.- %",        LCD_COLOR_HUMI );
LCD_ShowString( 12, 172, "Voltage",       LCD_COLOR_LABEL );
LCD_ShowString( 12, 200, "-.-- V",        LCD_COLOR_TEXT );
LCD_ShowString( 12, 236, "Status: WAIT",  LCD_COLOR_WARN );
LCD_ShowString( 12, 272, "OK:0    E:0   ", LCD_COLOR_LABEL );
```

并在 `main.c` 的 include 区加 `#include "lcd.h"`。

**每行都不超过 15 字符**：字体 16×24，屏宽 240px，`240 / 16 = 15`。最后那行 `"OK:0    E:0   "` 是 14 字符（含尾部空格），刚好给 S5 的 `OK:%-4lu E:%-4lu` 留位置。

> S5 会用 `App_LcdTask` 里的完整 UI 逻辑替换掉这段临时代码。

---

## S3.7 编译、烧录

```powershell
cd D:\STM32CubeMX-6.11.1-Win\project\Source_Study
cmake --preset Debug
cmake --build --preset Debug
arm-none-eabi-size build\Debug\Source_Study.elf
arm-none-eabi-objcopy -O binary build\Debug\Source_Study.elf build\Debug\firmware.bin
```

烧录：STM32CubeProgrammer 选 `build\Debug\Source_Study.elf` 下载；或

```powershell
openocd -f interface/stlink.cfg -f target/stm32f1x.cfg -c "program build/Debug/Source_Study.elf verify reset exit"
```

> Debug 下载后若停在 `main`，**再按一次 F5** 才继续运行（总索引里的约定）。

---

## S3.8 验证清单（全部打勾才进 S4）

- [ ] 屏**背光亮**（PB0 高电平）；排线插紧、供电正常。
- [ ] 屏上出现深色背景和白色标题 `DHT11 MONITOR`，不是全白也不是全黑。
- [ ] 9 行静态文字都完整显示，**右侧没有乱码碎块**；每行 ≤ 15 字符。
- [ ] 改动 `LCD_MADCTL` 能改变方向/上下颠倒（验证完改回 `0xA8`）。
- [ ] 在调试器里看 `LCD->LCD_REG` / `LCD->LCD_RAM` 地址分别是 `0x6C0007FE` / `0x6C000800`（bit11 区分命令/数据）。
- [ ] 确认 `MX_FSMC_Init()` 在 `LCD_Init()` 之前执行。
- [ ] `cmake --build --preset Debug` 零错误，`.elf` / `.bin` 都生成。

---

## S3.9 常见坑（先看这里，再翻原工程）

| 现象 | 原因 / 处理 |
|---|---|
| 屏完全不亮 | 背光 PB0 没置高、排线没插好、供电/复位问题；`LCD_Init()` 没跑到 |
| **亮但全白** | `MX_FSMC_Init()` 还没跑就调了 `LCD_Init()`；或 FSMC 时序太紧（`DataSetupTime` 加大到 6~8 试）；或面板极性反了 |
| **颜色全反**（暗色主题变白底黑字） | 面板是常白型，`LCD_INVERSION` 应为 `LCD_INVERSION_ON`（`0x21`）；判定法：整屏刷 `0x0000` 看是白还是黑 |
| **右侧/底部出现乱码碎块** | 某个字符串超过 15 字符，地址计数器越界**回绕**到左边继续画。用脚本 `len()` 数，别用眼睛数 |
| 红蓝颠倒 | MADCTL 的 BGR 位（bit3）不对 |
| 上下颠倒 / 横竖不对 | `LCD_MADCTL` 以实测为准（`0xA8` 正立；`0x68` 上下反；`0xC8`/`0x08` 横屏，且要交换 `LCD_W`/`LCD_H`） |
| 只显示一部分 | 坐标超界，或 `LCD_W`/`LCD_H` 与 MADCTL 不匹配 |
| 花屏 / 随机噪点 | FSMC 时序太紧、排线接触不良、`__HAL_AFIO_FSMCNADV_DISCONNECTED()` 漏了 |
| 命令和数据写反 | RS 没接 A10，或 `0x7FE` 算错；命令进不到命令寄存器 |
| 编译报 `lcdfont.h: No such file` | `Core/BSP` 没加进 include 路径，或字库没复制过去 |
| `HAL_Delay` 在 `LCD_Init()` 里卡死 | S1 的 TIM1 时基没配好，回 S1.2 检查 Timebase Source = TIM1 |

---

## S3.10 这一关你真正学到的东西

1. **FSMC 是把并行接口伪装成内存**：屏的两个寄存器被映射成两个地址，写地址就是写屏。
2. **地址线决定命令/数据**：RS 接 A10 → 16 位总线右移 → bit11 → 结构体基址 `0x7FE`，这条推导链要能自己复述。
3. **先初始化总线，再初始化设备**：`MX_FSMC_Init()` 必须在 `LCD_Init()` 之前。
4. **越界不是截断而是回绕**：15 字符限制是硬约束，S5 的定长字符串规则从这里来。

**完成判定**：S3.8 全部打勾 → 回复"下一步"，我展开 **S4：DHT11 + ADC 采样（DWT 微秒延时、4.7K 上拉、raw→mV）**。
