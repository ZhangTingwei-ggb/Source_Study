"""Build the staged lesson sources against the actual STM32 project objects."""

import argparse
import hashlib
import json
import re
import shlex
import subprocess
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
LESSONS = ROOT / "Lessons"
OUTPUT = ROOT / "build/Lessons"


def run(arguments):
    result = subprocess.run(arguments, cwd=ROOT, capture_output=True, text=True, errors="replace")
    if result.returncode:
        raise RuntimeError(result.stdout + result.stderr)
    return result.stdout + result.stderr


def replace_user_section(text, name, body):
    pattern = rf"(/\* USER CODE BEGIN {re.escape(name)} \*/).*?(/\* USER CODE END {re.escape(name)} \*/)"
    text, count = re.subn(pattern, lambda match: match[1] + "\n" + body + "\n" + match[2], text, flags=re.S)
    if count != 1:
        raise RuntimeError(f"Expected one USER CODE section named {name}, got {count}")
    return text


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stages", nargs="+", type=int, default=list(range(5, 13)))
    args = parser.parse_args()
    database = json.loads((ROOT / "build/Debug/compile_commands.json").read_text(encoding="utf-8"))
    reference = next(item for item in database if Path(item["file"]).name == "main.c")
    command = [value.strip('"') for value in shlex.split(reference["command"], posix=False)]
    compiler = command[0]
    flags = command[1:command.index("-o")]
    flags += ["-DHAL_UART_MODULE_ENABLED", "-DHAL_RTC_MODULE_ENABLED"]
    flags += [f"-I{LESSONS / name}" for name in ("S5", "S6", "S7", "S8", "S9", "S10", "S12")]
    OUTPUT.mkdir(parents=True, exist_ok=True)
    headers = list(LESSONS.rglob("*.h")) + list((ROOT / "Core/Inc").glob("*.h"))
    headers += list((ROOT / "Core/BSP").glob("*.h"))
    headers += [ROOT / "Third_Party/FreeRTOS/FreeRTOSConfig.h"]
    header_digest = hashlib.sha256(b"".join(path.read_bytes() for path in sorted(headers))).hexdigest()

    def compile_source(source, extra=()):
        source = Path(source)
        key = hashlib.sha256((str(source) + source.read_text(encoding="utf-8") + header_digest + repr(flags) + repr(list(extra))).encode()).hexdigest()[:16]
        destination = OUTPUT / f"{source.stem}-{key}.o"
        if not destination.exists():
            run([compiler, *flags, *extra, "-Werror", "-c", str(source), "-o", str(destination)])
        return destination

    hal_directory = ROOT / "Drivers/STM32F1xx_HAL_Driver/Src"
    extra_hal = [compile_source(hal_directory / name) for name in (
        "stm32f1xx_hal_uart.c", "stm32f1xx_hal_rtc.c", "stm32f1xx_hal_rtc_ex.c",
    )]
    normal_objects = []
    boot_objects = []
    for item in database:
        source = Path(item["file"])
        if source.name in ("main.c", "stm32f1xx_it.c"):
            continue
        obj = Path(item["output"])
        if not obj.exists():
            raise RuntimeError("Build the root Debug preset first")
        normal_objects.append(obj)
        if ("Third_Party" not in str(source)) and ("BSP" not in str(source)) and source.name != "stm32f1xx_hal_timebase_tim.c":
            boot_objects.append(obj)

    def link(stage, objects, linker_text, name):
        directory = OUTPUT / stage
        directory.mkdir(exist_ok=True)
        linker = directory / "memory.ld"
        linker.write_text(linker_text, encoding="utf-8")
        elf = directory / f"{name}.elf"
        output = run([compiler, "-mcpu=cortex-m3", "-mthumb", "--specs=nano.specs",
                      f"-T{linker}", "-Wl,--gc-sections", f"-Wl,-Map={directory / (name + '.map')}",
                      *map(str, objects), "-Wl,--start-group", "-lc", "-lm", "-Wl,--end-group", "-o", str(elf)])
        unexpected = [line for line in output.splitlines() if "warning:" in line and "RWX" not in line]
        if unexpected:
            raise RuntimeError("\n".join(unexpected))
        print(f"PASS {stage}: {elf.relative_to(ROOT)}", flush=True)

    original_main = (ROOT / "Core/Src/main.c").read_text(encoding="utf-8")
    original_it = (ROOT / "Core/Src/stm32f1xx_it.c").read_text(encoding="utf-8")
    original_linker = (ROOT / "STM32F103ZETx_FLASH.ld").read_text(encoding="utf-8")
    for stage in args.stages:
        stage_flags = [f"-DSTUDY_STAGE={stage}"]
        text = original_main
        includes = '#include "FreeRTOS.h"\n#include "task.h"\n#include "app_shared.h"'
        if stage == 10:
            includes += '\n#include "bsp_lowpower.h"'
        text = replace_user_section(text, "Includes", includes)
        for section in ("PTD", "PD", "PV", "PFP", "0"):
            text = replace_user_section(text, section, "")
        startup = "App_Start();"
        if stage == 10:
            startup = "BSP_LP_Init();\n(void)BSP_LP_EnterStopSec(2U);\n" + startup
        text = replace_user_section(text, "2", startup)
        text = replace_user_section(text, "1", "__enable_irq();" if stage == 12 else "")
        generated_main = OUTPUT / f"main-s{stage}.c"
        generated_main.write_text(text, encoding="utf-8")
        it_text = original_it
        handlers = ""
        if stage >= 6:
            handlers += ('#include "bsp_uart_dma.h"\n'
                         'void USART1_IRQHandler(void) { BSP_UART_IRQHandler(); }\n'
                         'void DMA1_Channel5_IRQHandler(void) { HAL_DMA_IRQHandler(&g_uart_rx_dma_handle); }\n')
        if stage >= 10:
            handlers += ('#include "bsp_lowpower.h"\n'
                         'void RTC_Alarm_IRQHandler(void) { HAL_RTC_AlarmIRQHandler(&g_rtc_handle); }\n')
        it_text = replace_user_section(it_text, "1", handlers)
        generated_it = OUTPUT / f"interrupts-s{stage}.c"
        generated_it.write_text(it_text, encoding="utf-8")
        objects = list(normal_objects) + extra_hal
        if stage == 12:
            system_name = "system_stm32f1xx.c"
            objects = [obj for obj in objects if system_name not in obj.name]
            system_text = (ROOT / "Core/Src" / system_name).read_text(encoding="utf-8")
            system_text = system_text.replace("/* #define USER_VECT_TAB_ADDRESS */", "#define USER_VECT_TAB_ADDRESS")
            system_text = system_text.replace("#define VECT_TAB_OFFSET         0x00000000U", "#define VECT_TAB_OFFSET         0x00008000U")
            generated_system = OUTPUT / "system-app.c"
            generated_system.write_text(system_text, encoding="utf-8")
            objects.append(compile_source(generated_system, stage_flags))
        sources = [generated_main, generated_it, LESSONS / "S5/app.c"]
        sources.append(LESSONS / f"S{min(stage, 8)}/uart_task.c")
        if stage >= 6:
            sources += [LESSONS / "S6/ring_buffer.c", LESSONS / "S6/bsp_uart_dma.c"]
        if stage >= 7:
            sources += [LESSONS / "S7/crc16.c", LESSONS / "S7/custom_protocol.c",
                        LESSONS / ("S9/param_storage.c" if stage >= 9 else "S7/param_storage.c")]
        if stage >= 8:
            sources.append(LESSONS / "S8/modbus_rtu.c")
        if stage >= 9:
            sources.append(LESSONS / "S9/bsp_flash.c")
        if stage >= 10:
            sources.append(LESSONS / "S10/bsp_lowpower.c")
        objects += [compile_source(source, stage_flags) for source in sources]
        linker_text = original_linker
        if stage >= 9:
            linker_text = linker_text.replace("LENGTH = 512K", "LENGTH = 510K")
        if stage == 12:
            linker_text = re.sub(r"FLASH \(rx\).*?:.*?LENGTH = \d+K", "FLASH (rx) : ORIGIN = 0x08008000, LENGTH = 224K", linker_text)
        link(f"S{stage}", objects, linker_text, f"Source_Study_S{stage}")

    if 12 in args.stages:
        boot = compile_source(LESSONS / "S12/main.c", ["-Os"])
        boot_linker = original_linker.replace("LENGTH = 512K", "LENGTH = 32K")
        link("Bootloader", [*boot_objects, *extra_hal, boot], boot_linker, "Bootloader_Study")


if __name__ == "__main__":
    main()
