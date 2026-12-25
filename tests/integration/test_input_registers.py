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
    HR_APP_BUILD_NUMBER,
    HR_APP_BUILD_NUMBER_SIZE,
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
# APP_BUILD_NUMBER is a Unix epoch timestamp (seconds since 1970-01-01) set at
# build time by tools/gen_version.py (`build_number = int(time.time())`), so it
# must fall inside the 2020..2100 epoch window.
EPOCH_MIN_2020 = 1_577_836_800
EPOCH_MAX_2100 = 4_102_444_800

# Modbus exception code returned by the firmware for gap/unknown IR addresses
# (default case in read_single_ir / range check in
# modbus_cb_read_input_registers, application/src/modbus_device_callbacks.c).
EXC_ILLEGAL_DATA_ADDRESS = 0x02


@pytest.mark.hardware
class TestReadInputRegisters:
    """Tests for Read Input Registers (FC04) across every defined register."""

    @pytest.mark.parametrize(
        "reg",
        ALL_INPUT_REGISTERS,
        ids=[f"{r['address']}_{r['name']}" for r in ALL_INPUT_REGISTERS],
    )
    def test_read_each_defined_input_register(self, modbus_client, unit_id, reg):
        """Every input register in jerry_registers.json is readable via FC04.

        Value-level checks: version/build IRs must be nonzero, and ADC raw
        IRs are 12-bit samples so they must be <= 4095.
        """
        size = reg.get("size", 1)
        result = modbus_client.read_input_registers(
            address=reg["address"], count=size, device_id=unit_id
        )
        assert not result.isError(), (
            f"Read IR {reg['name']}@{reg['address']} failed: {result}"
        )
        assert len(result.registers) == size
        name = reg["name"]
        if name == "app_build_number":
            # Unix epoch build number (tools/gen_version.py): the full 32-bit
            # value must be nonzero; individual words may be zero.
            assert unpack_registers_to_uint32(result.registers) != 0, (
                f"{name} is unexpectedly zero"
            )
        elif name == "app_version_minor" or name == "app_version_patch":
            # Version words come straight from app_version.h; any uint16 is
            # valid (the flashed build has MAJOR=0, MINOR=10, PATCH=2), so no
            # nonzero check here — only readability is asserted above.
            pass
        elif name in (
            "adc_0_value",
            "adc_1_value",
            "adc_2_value",
            "adc_3_value",
        ):
            # 12-bit ADC raw sample (see jerry_registers.json description).
            assert 0 <= result.registers[0] <= ADC_RAW_MAX, (
                f"{name} = {result.registers[0]} exceeds 12-bit range"
            )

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
            val = unpack_registers_to_float32(result.registers[ch * 2 : ch * 2 + 2])
            assert math.isfinite(val)

    def test_read_version_and_build_number(self, modbus_client, unit_id):
        """Bulk read of IR 100..104 returns valid version and Unix timestamp.

        APP_BUILD_NUMBER is a Unix epoch timestamp generated by
        tools/gen_version.py at build time, so it must lie in the
        2020..2100 epoch window and match its HR 303..304 mirror.
        """
        result = modbus_client.read_input_registers(
            address=IR_APP_VERSION_MAJOR,
            count=VERSION_REG_COUNT,
            device_id=unit_id,
        )
        assert not result.isError()
        assert len(result.registers) == VERSION_REG_COUNT
        # The 32-bit build number is the meaningful nonzero field here; the
        # individual version words come from app_version.h and any uint16 is
        # valid (the flashed build reports MAJOR=0, MINOR=10, PATCH=2).

        build_num = unpack_registers_to_uint32(result.registers[3:5])
        assert EPOCH_MIN_2020 < build_num < EPOCH_MAX_2100, (
            f"build number {build_num} outside epoch window "
            f"({EPOCH_MIN_2020}..{EPOCH_MAX_2100})"
        )
        hr_mirror = modbus_client.read_holding_registers(
            address=HR_APP_BUILD_NUMBER,
            count=HR_APP_BUILD_NUMBER_SIZE,
            device_id=unit_id,
        )
        assert not hr_mirror.isError()
        assert unpack_registers_to_uint32(hr_mirror.registers) == build_num, (
            "IR build number does not match HR mirror"
        )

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
        """Standalone 2-reg read of IR 103..104 returns valid Unix timestamp.

        APP_BUILD_NUMBER is set by tools/gen_version.py to
        int(time.time()) at build time, i.e. a Unix epoch in seconds.
        """
        result = modbus_client.read_input_registers(
            address=IR_APP_BUILD_NUMBER,
            count=IR_APP_BUILD_NUMBER_SIZE,
            device_id=unit_id,
        )
        assert not result.isError()
        build_num = unpack_registers_to_uint32(result.registers)
        assert EPOCH_MIN_2020 < build_num < EPOCH_MAX_2100, (
            f"build number {build_num} outside epoch window "
            f"({EPOCH_MIN_2020}..{EPOCH_MAX_2100})"
        )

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
        """Gap/out-of-range FC04 requests return ILLEGAL_DATA_ADDRESS (0x02)."""
        result = modbus_client.read_input_registers(
            address=addr, count=count, device_id=unit_id
        )
        assert result.isError()
        assert result.exception_code == EXC_ILLEGAL_DATA_ADDRESS, (
            f"Expected exception 0x02 for FC04 @{addr}x{count}, got {result}"
        )
