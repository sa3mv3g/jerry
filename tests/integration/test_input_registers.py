"""Modbus Input Registers Integration Tests (FC04).

Covers all 12 input registers declared in config/jerry_registers.json:
  - 0..3     adc_0..3_value              (uint16, 12-bit raw ADC)
  - 4..11    adc_0..3_calibrated_value   (float32, 2 regs each)
  - 100..102 app_version_major/minor/patch (uint16)
  - 103..104 app_build_number            (uint32, 2 regs)
  - Mirror consistency against holding registers 300..304
  - Gap and out-of-range address error handling
"""

import math

import pytest
from register_map import unpack_registers_to_float32, unpack_registers_to_uint32
from test_config import (
    HR_APP_VERSION_MAJOR,
    IR_ADC_0_CALIBRATED,
    IR_ADC_0_VALUE,
    IR_APP_BUILD_NUMBER,
    IR_APP_BUILD_NUMBER_SIZE,
    IR_APP_VERSION_MAJOR,
    IR_MAX_ADDR,
    REG_MAP,
)

ALL_INPUT_REGISTERS = REG_MAP.all_input_registers()
ADC_CAL_IRS = [
    r for r in ALL_INPUT_REGISTERS if r["name"].endswith("_calibrated_value")
]
ADC_CHANNEL_COUNT = 4
ADC_CAL_REG_COUNT = 8
ADC_RAW_MAX = 4095
VERSION_REG_COUNT = 5
EPOCH_MIN_2020 = 1_577_836_800
EPOCH_MAX_2100 = 4_102_444_800


@pytest.mark.hardware
class TestReadInputRegisters:
    """Tests for Read Input Registers (FC04) across every defined register."""

    @pytest.mark.parametrize(
        "reg",
        ALL_INPUT_REGISTERS,
        ids=[f"{r['address']}_{r['name']}" for r in ALL_INPUT_REGISTERS],
    )
    def test_read_each_defined_input_register(
        self, modbus_client, unit_id, reg
    ):
        """Every input register in jerry_registers.json is readable via FC04."""
        size = reg.get("size", 1)
        result = modbus_client.read_input_registers(
            address=reg["address"], count=size, device_id=unit_id
        )
        assert not result.isError(), (
            f"Read IR {reg['name']}@{reg['address']} failed: {result}"
        )
        assert len(result.registers) == size

    def test_read_all_adc_raw_bulk(self, modbus_client, unit_id):
        """Bulk read of ADC raw channels 0..3 (IR 0..3) succeeds."""
        result = modbus_client.read_input_registers(
            address=IR_ADC_0_VALUE, count=ADC_CHANNEL_COUNT, device_id=unit_id
        )
        assert not result.isError()
        assert len(result.registers) == ADC_CHANNEL_COUNT
        for val in result.registers:
            assert 0 <= val <= ADC_RAW_MAX

    @pytest.mark.parametrize(
        "reg",
        ADC_CAL_IRS,
        ids=[r["name"] for r in ADC_CAL_IRS],
    )
    def test_read_each_adc_calibrated_float_is_finite(
        self, modbus_client, unit_id, reg
    ):
        """Each calibrated ADC float (IR 4..11) decodes to a finite float32."""
        result = modbus_client.read_input_registers(
            address=reg["address"], count=2, device_id=unit_id
        )
        assert not result.isError()
        val = unpack_registers_to_float32(result.registers)
        assert math.isfinite(val), f"{reg['name']} returned non-finite {val}"

    def test_read_all_adc_calibrated_bulk(self, modbus_client, unit_id):
        """Bulk read of all 4 calibrated ADC floats (IR 4..11, 8 regs)."""
        result = modbus_client.read_input_registers(
            address=IR_ADC_0_CALIBRATED,
            count=ADC_CAL_REG_COUNT,
            device_id=unit_id,
        )
        assert not result.isError()
        assert len(result.registers) == ADC_CAL_REG_COUNT
        for ch in range(ADC_CHANNEL_COUNT):
            val = unpack_registers_to_float32(
                result.registers[ch * 2 : ch * 2 + 2]
            )
            assert math.isfinite(val)

    def test_read_version_and_build_number(self, modbus_client, unit_id):
        """Bulk read of IR 100..104 returns valid version and Unix timestamp."""
        result = modbus_client.read_input_registers(
            address=IR_APP_VERSION_MAJOR,
            count=VERSION_REG_COUNT,
            device_id=unit_id,
        )
        assert not result.isError()
        assert len(result.registers) == VERSION_REG_COUNT

        build_num = unpack_registers_to_uint32(result.registers[3:5])
        assert EPOCH_MIN_2020 < build_num < EPOCH_MAX_2100

    def test_version_input_registers_match_holding_mirrors(
        self, modbus_client, unit_id
    ):
        """IR 100..104 matches HR 300..304 exactly."""
        ir_res = modbus_client.read_input_registers(
            address=IR_APP_VERSION_MAJOR,
            count=VERSION_REG_COUNT,
            device_id=unit_id,
        )
        hr_res = modbus_client.read_holding_registers(
            address=HR_APP_VERSION_MAJOR,
            count=VERSION_REG_COUNT,
            device_id=unit_id,
        )
        assert not ir_res.isError()
        assert not hr_res.isError()
        assert ir_res.registers == hr_res.registers

    def test_read_build_number_standalone(self, modbus_client, unit_id):
        """Standalone 2-reg read of IR 103..104 returns valid Unix timestamp."""
        result = modbus_client.read_input_registers(
            address=IR_APP_BUILD_NUMBER,
            count=IR_APP_BUILD_NUMBER_SIZE,
            device_id=unit_id,
        )
        assert not result.isError()
        build_num = unpack_registers_to_uint32(result.registers)
        assert EPOCH_MIN_2020 < build_num < EPOCH_MAX_2100

    @pytest.mark.parametrize(
        "addr,count",
        [
            (12, 1),
            (50, 1),
            (99, 1),
            (10, 4),
            (IR_MAX_ADDR + 1, 1),
            (65535, 1),
        ],
        ids=[
            "gap_12",
            "gap_50",
            "gap_99",
            "span_gap_10_13",
            "past_max",
            "addr_65535",
        ],
    )
    def test_read_input_register_invalid_or_gap(
        self, modbus_client, unit_id, addr, count
    ):
        """Gap or out-of-range FC04 requests return a Modbus exception."""
        result = modbus_client.read_input_registers(
            address=addr, count=count, device_id=unit_id
        )
        assert result.isError()
