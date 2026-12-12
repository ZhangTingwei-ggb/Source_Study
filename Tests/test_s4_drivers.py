"""Exercise the actual ARM ELF with simulated GPIO timing and HAL results."""

import bisect
import struct
import sys
import unittest
from pathlib import Path

from elftools.elf.elffile import ELFFile
from unicorn import Uc, UC_ARCH_ARM, UC_HOOK_CODE, UC_HOOK_MEM_READ
from unicorn import UC_MODE_MCLASS, UC_MODE_THUMB
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0
from unicorn.arm_const import UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_SP


ELF_PATH = Path(__file__).resolve().parents[1] / "build/Debug/Source_Study.elf"
if len(sys.argv) > 1 and not sys.argv[1].startswith("-"):
    ELF_PATH = Path(sys.argv.pop(1)).resolve()


class DriverMachine:
    """Run firmware instructions, replacing hardware and RTOS entry points."""

    RETURN_ADDRESS = 0x0807FF00
    OUTPUT_ADDRESS = 0x2000D000
    CYCCNT_ADDRESS = 0xE0001004
    ADC1_ADDRESS = 0x40012400
    CYCLES_PER_US = 72

    def __init__(self):
        self.uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
        for address, size in (
            (0x08000000, 0x80000),
            (0x20000000, 0x10000),
            (0x40000000, 0x30000),
            (0xE0001000, 0x1000),
            (0xE000E000, 0x1000),
        ):
            self.uc.mem_map(address, size)

        with ELF_PATH.open("rb") as stream:
            elf = ELFFile(stream)
            for segment in elf.iter_segments():
                if segment["p_type"] == "PT_LOAD" and segment["p_filesz"]:
                    self.uc.mem_write(segment["p_vaddr"], segment.data())
            self.symbols = {
                symbol.name: symbol["st_value"]
                for symbol in elf.get_section_by_name(".symtab").iter_symbols()
                if symbol.name
            }

        # The ELF starts at 8 MHz; production main configures 72 MHz before init.
        self.write_symbol("SystemCoreClock", 72000000, 4)

        self.cycles = 0
        self.critical_depth = 0
        self.scheduler_state = 2  # taskSCHEDULER_RUNNING
        self.error_count = 0
        self.calls = []
        self.delays = []
        self.host_level = 1
        self.release_cycles = None
        self.last_gpio_mode = None
        self.frame = [55, 0, 24, 0, 79]
        self.fault = None
        self.fault_bit = 12
        self.start_status = 0
        self.poll_status = 0
        self.stop_status = 0
        self.init_status = 0
        self.channel_status = 0
        self.calibration_status = 0
        self.adc_value = 2048
        self._build_waveform()

        names = (
            "xTaskGetSchedulerState", "vTaskDelay", "vPortEnterCritical",
            "vPortExitCritical", "HAL_GPIO_Init", "HAL_GPIO_WritePin",
            "HAL_GPIO_ReadPin", "Error_Handler", "HAL_RCCEx_PeriphCLKConfig",
            "HAL_ADC_Init", "HAL_ADC_ConfigChannel", "HAL_ADCEx_Calibration_Start",
            "HAL_ADC_Start", "HAL_ADC_PollForConversion", "HAL_ADC_GetValue",
            "HAL_ADC_Stop",
        )
        self.stubs = {
            self.symbols[name] & ~1: name for name in names if name in self.symbols
        }
        self.uc.hook_add(UC_HOOK_CODE, self._on_instruction)
        self.uc.hook_add(
            UC_HOOK_MEM_READ, self._on_counter_read,
            begin=self.CYCCNT_ADDRESS, end=self.CYCCNT_ADDRESS + 3,
        )

    def _build_waveform(self):
        # Idle high, response low/high, 40 MSB-first bits, final low, then idle.
        self.edges = [0]
        self.levels = [1]
        elapsed_us = 30

        def append_level(level, duration_us):
            nonlocal elapsed_us
            self.edges.append(elapsed_us * self.CYCLES_PER_US)
            self.levels.append(level)
            elapsed_us += duration_us

        append_level(0, 80)
        append_level(1, 80)
        bit_index = 0
        for value in self.frame:
            for bit in range(7, -1, -1):
                if bit_index == self.fault_bit and self.fault == "missing_rise":
                    append_level(0, 0)
                    return
                append_level(0, 50)
                if bit_index == self.fault_bit and self.fault == "missing_fall":
                    append_level(1, 0)
                    return
                append_level(1, 70 if value & (1 << bit) else 27)
                bit_index += 1
        append_level(0, 50)
        append_level(1, 0)

    def write_symbol(self, name, value, size=1):
        self.uc.mem_write(self.symbols[name], value.to_bytes(size, "little"))

    def read_symbol(self, name, size=1):
        return int.from_bytes(self.uc.mem_read(self.symbols[name], size), "little")

    def read_output(self, size):
        return bytes(self.uc.mem_read(self.OUTPUT_ADDRESS, size))

    def call(self, name, *arguments):
        self.uc.reg_write(UC_ARM_REG_SP, 0x2000F000)
        self.uc.reg_write(UC_ARM_REG_LR, self.RETURN_ADDRESS | 1)
        for register, value in zip(
            (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2), arguments
        ):
            self.uc.reg_write(register, value)
        self.uc.emu_start(self.symbols[name] | 1, self.RETURN_ADDRESS, count=500000)
        if self.uc.reg_read(UC_ARM_REG_PC) != self.RETURN_ADDRESS:
            raise AssertionError(f"{name} exceeded the instruction limit")
        return self.uc.reg_read(UC_ARM_REG_R0)

    def _on_counter_read(self, uc, access, address, size, value, user_data):
        uc.mem_write(self.CYCCNT_ADDRESS, struct.pack("<I", self.cycles & 0xFFFFFFFF))

    def _on_instruction(self, uc, address, size, user_data):
        # This is a deterministic test clock, not a cycle-accurate MCU model.
        self.cycles += 4
        name = self.stubs.get(address)
        if name is None:
            return
        self.calls.append(name)
        result = 0
        if name == "xTaskGetSchedulerState":
            result = self.scheduler_state
        elif name == "vTaskDelay":
            ticks = uc.reg_read(UC_ARM_REG_R0)
            self.delays.append(ticks)
            self.cycles += ticks * 72000
        elif name == "vPortEnterCritical":
            self.critical_depth += 1
        elif name == "vPortExitCritical":
            self.critical_depth -= 1
            if self.critical_depth < 0:
                raise AssertionError("Unbalanced critical section")
        elif name == "HAL_GPIO_Init":
            pointer = uc.reg_read(UC_ARM_REG_R1)
            self.last_gpio_mode = struct.unpack("<I", uc.mem_read(pointer + 4, 4))[0]
        elif name == "HAL_GPIO_WritePin":
            level = uc.reg_read(UC_ARM_REG_R2)
            if level == 1 and self.host_level == 0:
                if self.critical_depth != 1:
                    raise AssertionError("Bus release must be protected")
                self.release_cycles = self.cycles
                self._build_waveform()
            self.host_level = level
        elif name == "HAL_GPIO_ReadPin":
            if self.fault == "stuck_high":
                result = 1
            elif self.fault == "stuck_low":
                result = 0
            else:
                elapsed = self.cycles - self.release_cycles
                result = self.levels[bisect.bisect_right(self.edges, elapsed) - 1]
        elif name == "Error_Handler":
            # Permit a return so each init failure can be inspected by the test.
            self.error_count += 1
        else:
            result = {
                "HAL_ADC_Init": self.init_status,
                "HAL_ADC_ConfigChannel": self.channel_status,
                "HAL_ADCEx_Calibration_Start": self.calibration_status,
                "HAL_ADC_Start": self.start_status,
                "HAL_ADC_PollForConversion": self.poll_status,
                "HAL_ADC_GetValue": self.adc_value,
                "HAL_ADC_Stop": self.stop_status,
            }.get(name, 0)
        uc.reg_write(UC_ARM_REG_R0, result)
        uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))


class S4DriverTests(unittest.TestCase):
    def setUp(self):
        self.machine = DriverMachine()

    def read_dht(self):
        machine = self.machine
        machine.call("DHT11_Init")
        machine.uc.mem_write(machine.OUTPUT_ADDRESS, b"\x65\x66\x67\x68\x69")
        return machine.call("DHT11_Read", machine.OUTPUT_ADDRESS)

    def assert_dht_cleanup(self):
        self.assertEqual(self.machine.critical_depth, 0)
        self.assertEqual(self.machine.last_gpio_mode, 0)  # GPIO_MODE_INPUT
        self.assertEqual(self.machine.host_level, 1)

    def test_dht_valid_frame(self):
        self.assertEqual(self.read_dht(), 1)
        self.assertEqual(self.machine.read_output(5), bytes([55, 0, 24, 0, 1]))
        self.assertEqual(self.machine.delays, [1001, 21])
        self.assert_dht_cleanup()

    def test_dht_valid_zero_bytes_are_not_timeouts(self):
        self.machine.frame = [0, 0, 0, 0, 0]
        self.assertEqual(self.read_dht(), 1)
        self.assertEqual(self.machine.read_output(5), bytes([0, 0, 0, 0, 1]))
        self.assert_dht_cleanup()

    def test_dht_checksum_failure_preserves_output(self):
        self.machine.frame[-1] ^= 1
        self.assertEqual(self.read_dht(), 0)
        self.assertEqual(self.machine.read_output(5), b"\x65\x66\x67\x68\x69")
        self.assert_dht_cleanup()

    def test_dht_missing_edges_preserve_output_and_release_bus(self):
        for fault in ("stuck_high", "stuck_low", "missing_rise", "missing_fall"):
            with self.subTest(fault=fault):
                self.machine = DriverMachine()
                self.machine.fault = fault
                self.assertEqual(self.read_dht(), 0)
                self.assertEqual(self.machine.read_output(5), b"\x65\x66\x67\x68\x69")
                self.assert_dht_cleanup()

    def test_dht_counter_wrap_during_frame(self):
        self.machine.call("DHT11_Init")
        self.machine.cycles = (1 << 32) - 21 * 72000 - 500 * 72
        self.assertEqual(self.machine.call("DHT11_Read", self.machine.OUTPUT_ADDRESS), 1)
        self.assertEqual(self.machine.read_output(5), bytes([55, 0, 24, 0, 1]))
        self.assert_dht_cleanup()

    def test_dht_missing_init_and_null_do_not_touch_bus(self):
        self.assertEqual(self.machine.call("DHT11_Read", self.machine.OUTPUT_ADDRESS), 0)
        self.machine.call("DHT11_Init")
        self.machine.calls.clear()
        self.assertEqual(self.machine.call("DHT11_Read", 0), 0)
        self.assertNotIn("HAL_GPIO_WritePin", self.machine.calls)

    def test_dht_init_requires_scheduler(self):
        self.machine.scheduler_state = 1  # taskSCHEDULER_NOT_STARTED
        self.machine.call("DHT11_Init")
        self.assertEqual(self.machine.error_count, 1)
        self.assertEqual(self.machine.delays, [])

    def test_adc_rejects_missing_init_and_null(self):
        self.machine.uc.mem_write(self.machine.OUTPUT_ADDRESS, b"\x34\x12")
        self.assertEqual(self.machine.call("BSP_ADC_TryReadRaw", self.machine.OUTPUT_ADDRESS), 1)
        self.machine.write_symbol("s_adc_initialized", 1)
        self.assertEqual(self.machine.call("BSP_ADC_TryReadRaw", 0), 1)
        self.assertEqual(self.machine.read_output(2), b"\x34\x12")
        self.assertNotIn("HAL_ADC_Start", self.machine.calls)

    def test_adc_success_updates_output_and_cache(self):
        self.machine.call("BSP_ADC_Init")
        self.assertEqual(self.machine.call("BSP_ADC_TryReadRaw", self.machine.OUTPUT_ADDRESS), 0)
        self.assertEqual(int.from_bytes(self.machine.read_output(2), "little"), 2048)
        self.assertEqual(self.machine.read_symbol("s_last_raw", 2), 2048)

    def test_adc_failures_preserve_output_and_cache(self):
        for stage, status in (("start", 2), ("poll", 3), ("stop", 1)):
            with self.subTest(stage=stage):
                self.machine = DriverMachine()
                self.machine.call("BSP_ADC_Init")
                self.machine.uc.mem_write(self.machine.OUTPUT_ADDRESS, b"\x34\x12")
                self.machine.write_symbol("s_last_raw", 321, 2)
                setattr(self.machine, f"{stage}_status", status)
                self.assertEqual(self.machine.call("BSP_ADC_TryReadRaw", self.machine.OUTPUT_ADDRESS), status)
                self.assertEqual(self.machine.read_output(2), b"\x34\x12")
                self.assertEqual(self.machine.read_symbol("s_last_raw", 2), 321)
                self.assertEqual("HAL_ADC_Stop" in self.machine.calls, stage != "start")

    def test_adc_keeps_conversion_error_if_stop_also_fails(self):
        self.machine.call("BSP_ADC_Init")
        self.machine.poll_status = 3
        self.machine.stop_status = 1
        self.assertEqual(self.machine.call("BSP_ADC_TryReadRaw", self.machine.OUTPUT_ADDRESS), 3)

    def test_adc_init_failure_does_not_mark_ready(self):
        for stage in ("init", "channel", "calibration"):
            with self.subTest(stage=stage):
                self.machine = DriverMachine()
                setattr(self.machine, f"{stage}_status", 1)
                self.machine.call("BSP_ADC_Init")
                self.assertEqual(self.machine.error_count, 1)
                self.assertEqual(self.machine.read_symbol("s_adc_initialized"), 0)

    def test_adc_init_is_idempotent(self):
        self.machine.call("BSP_ADC_Init")
        self.machine.call("BSP_ADC_Init")
        self.assertEqual(self.machine.calls.count("HAL_ADC_Init"), 1)
        self.assertEqual(self.machine.calls.count("HAL_ADCEx_Calibration_Start"), 1)

    def test_adc_callback_only_configures_adc1(self):
        pointer = self.machine.symbols["s_adc_handle"]
        self.machine.call("HAL_ADC_MspInit", 0)
        self.machine.call("HAL_ADC_MspInit", pointer)
        self.assertNotIn("HAL_GPIO_Init", self.machine.calls)
        self.machine.write_symbol("s_adc_handle", self.machine.ADC1_ADDRESS, 4)
        self.machine.call("HAL_ADC_MspInit", pointer)
        self.assertIn("HAL_RCCEx_PeriphCLKConfig", self.machine.calls)
        self.assertIn("HAL_GPIO_Init", self.machine.calls)

    def test_adc_millivolts_endpoints_and_midpoint(self):
        for raw in (0, 1, 2048, 4095):
            with self.subTest(raw=raw):
                self.assertEqual(self.machine.call("BSP_ADC_ToMillivolt", raw), raw * 3300 // 4095)


if __name__ == "__main__":
    unittest.main(verbosity=2)
