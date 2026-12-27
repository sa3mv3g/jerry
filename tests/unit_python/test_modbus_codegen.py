"""
Unit Tests for Modbus Code Generator

This module tests the modbus_codegen.py tool, specifically:
- MAX_ADDR calculation for multi-register values (uint32)
- Address range calculations
- Configuration preprocessing
- Pinning generated header macros to the real config/jerry_registers.json
"""

import json
import re
import sys
from pathlib import Path

import pytest

# Add tools directory to path for importing modbus_codegen
sys.path.insert(
    0, str(Path(__file__).parent.parent.parent / "tools" / "modbus_codegen")
)

from modbus_codegen import ModbusCodeGenerator


class TestMaxAddrCalculation:
    """Tests for MAX_ADDR calculation with multi-register values."""

    @pytest.fixture
    def generator(self, tmp_path):
        """Create a ModbusCodeGenerator instance with templates."""
        template_dir = (
            Path(__file__).parent.parent.parent
            / "tools"
            / "modbus_codegen"
            / "templates"
        )
        return ModbusCodeGenerator(template_dir=template_dir)

    def test_single_register_max_addr(self, generator):
        """Test MAX_ADDR calculation with single-register (uint16) values only."""
        config = {
            "device": {"name": "test_device"},
            "registers": {
                "holding_registers": [
                    {"name": "reg1", "address": 100, "data_type": "uint16"},
                    {"name": "reg2", "address": 101, "data_type": "uint16"},
                    {"name": "reg3", "address": 102, "data_type": "uint16"},
                ]
            },
        }

        processed = generator._preprocess_config(config)

        # With single registers, max_addr should be the highest address
        assert processed["stats"]["holding_registers_max_addr"] == 102
        assert processed["stats"]["holding_registers_min_addr"] == 100

    def test_multi_register_max_addr_uint32(self, generator):
        """Test MAX_ADDR calculation with uint32 (2 registers) at the end.

        This is the bug that was fixed: when a uint32 is at address 303,
        it spans addresses 303-304, so MAX_ADDR should be 304, not 303.
        """
        config = {
            "device": {"name": "test_device"},
            "registers": {
                "holding_registers": [
                    {"name": "reg1", "address": 100, "data_type": "uint16"},
                    {"name": "reg2", "address": 200, "data_type": "uint16"},
                    {
                        "name": "build_number",
                        "address": 303,
                        "data_type": "uint32",
                        "size": 2,
                    },
                ]
            },
        }

        processed = generator._preprocess_config(config)

        # uint32 at address 303 spans 303-304, so max_addr should be 304
        assert processed["stats"]["holding_registers_max_addr"] == 304
        assert processed["stats"]["holding_registers_min_addr"] == 100

    def test_multi_register_max_addr_in_middle(self, generator):
        """Test MAX_ADDR when uint32 is in the middle, not at the end."""
        config = {
            "device": {"name": "test_device"},
            "registers": {
                "holding_registers": [
                    {"name": "reg1", "address": 100, "data_type": "uint16"},
                    {
                        "name": "build_number",
                        "address": 200,
                        "data_type": "uint32",
                        "size": 2,
                    },
                    {"name": "reg3", "address": 500, "data_type": "uint16"},
                ]
            },
        }

        processed = generator._preprocess_config(config)

        # reg3 at 500 is the highest, so max_addr should be 500
        assert processed["stats"]["holding_registers_max_addr"] == 500
        assert processed["stats"]["holding_registers_min_addr"] == 100

    def test_input_registers_max_addr(self, generator):
        """Test MAX_ADDR calculation for input registers with uint32."""
        config = {
            "device": {"name": "test_device"},
            "registers": {
                "input_registers": [
                    {"name": "reg1", "address": 0, "data_type": "uint16"},
                    {"name": "reg2", "address": 50, "data_type": "uint16"},
                    {
                        "name": "build_number",
                        "address": 103,
                        "data_type": "uint32",
                        "size": 2,
                    },
                ]
            },
        }

        processed = generator._preprocess_config(config)

        # uint32 at address 103 spans 103-104, so max_addr should be 104
        assert processed["stats"]["input_registers_max_addr"] == 104
        assert processed["stats"]["input_registers_min_addr"] == 0

    def test_coils_max_addr(self, generator):
        """Test MAX_ADDR calculation for coils (always size 1)."""
        config = {
            "device": {"name": "test_device"},
            "registers": {
                "coils": [
                    {"name": "coil1", "address": 0},
                    {"name": "coil2", "address": 5},
                    {"name": "coil3", "address": 10},
                ]
            },
        }

        processed = generator._preprocess_config(config)

        # Coils are always size 1
        assert processed["stats"]["coils_max_addr"] == 10
        assert processed["stats"]["coils_min_addr"] == 0

    def test_discrete_inputs_max_addr(self, generator):
        """Test MAX_ADDR calculation for discrete inputs (always size 1)."""
        config = {
            "device": {"name": "test_device"},
            "registers": {
                "discrete_inputs": [
                    {"name": "di1", "address": 0},
                    {"name": "di2", "address": 7},
                    {"name": "di3", "address": 15},
                ]
            },
        }

        processed = generator._preprocess_config(config)

        # Discrete inputs are always size 1
        assert processed["stats"]["discrete_inputs_max_addr"] == 15
        assert processed["stats"]["discrete_inputs_min_addr"] == 0

    def test_empty_registers(self, generator):
        """Test MAX_ADDR calculation with empty register lists."""
        config = {
            "device": {"name": "test_device"},
            "registers": {
                "holding_registers": [],
                "input_registers": [],
                "coils": [],
                "discrete_inputs": [],
            },
        }

        processed = generator._preprocess_config(config)

        # Empty lists should have 0 for both min and max
        assert processed["stats"]["holding_registers_max_addr"] == 0
        assert processed["stats"]["holding_registers_min_addr"] == 0
        assert processed["stats"]["input_registers_max_addr"] == 0
        assert processed["stats"]["input_registers_min_addr"] == 0

    def test_missing_size_defaults_to_one(self, generator):
        """Test that missing 'size' field defaults to 1."""
        config = {
            "device": {"name": "test_device"},
            "registers": {
                "holding_registers": [
                    {"name": "reg1", "address": 100},  # No size specified
                    {"name": "reg2", "address": 200},  # No size specified
                ]
            },
        }

        processed = generator._preprocess_config(config)

        # Without size, each register is size 1
        assert processed["stats"]["holding_registers_max_addr"] == 200
        assert processed["stats"]["holding_registers_min_addr"] == 100

    def test_jerry_device_scenario(self, generator):
        """Test the actual Jerry device scenario that exposed the bug.

        The jerry_registers.json has:
        - Holding register app_build_number at address 303 with size 2 (uint32)
        - Input register app_build_number at address 103 with size 2 (uint32)

        Before the fix:
        - JERRY_DEVICE_HR_MAX_ADDR was 303 (wrong)
        - JERRY_DEVICE_IR_MAX_ADDR was 103 (wrong)

        After the fix:
        - JERRY_DEVICE_HR_MAX_ADDR should be 304
        - JERRY_DEVICE_IR_MAX_ADDR should be 104
        """
        config = {
            "device": {"name": "jerry_device"},
            "registers": {
                "holding_registers": [
                    {
                        "name": "device_id",
                        "address": 0,
                        "data_type": "uint16",
                        "size": 1,
                    },
                    {
                        "name": "firmware_major",
                        "address": 300,
                        "data_type": "uint16",
                        "size": 1,
                    },
                    {
                        "name": "firmware_minor",
                        "address": 301,
                        "data_type": "uint16",
                        "size": 1,
                    },
                    {
                        "name": "firmware_patch",
                        "address": 302,
                        "data_type": "uint16",
                        "size": 1,
                    },
                    {
                        "name": "app_build_number",
                        "address": 303,
                        "data_type": "uint32",
                        "size": 2,
                    },
                ],
                "input_registers": [
                    {
                        "name": "device_status",
                        "address": 0,
                        "data_type": "uint16",
                        "size": 1,
                    },
                    {
                        "name": "firmware_major",
                        "address": 100,
                        "data_type": "uint16",
                        "size": 1,
                    },
                    {
                        "name": "firmware_minor",
                        "address": 101,
                        "data_type": "uint16",
                        "size": 1,
                    },
                    {
                        "name": "firmware_patch",
                        "address": 102,
                        "data_type": "uint16",
                        "size": 1,
                    },
                    {
                        "name": "app_build_number",
                        "address": 103,
                        "data_type": "uint32",
                        "size": 2,
                    },
                ],
            },
        }

        processed = generator._preprocess_config(config)

        # This is the critical assertion that validates the bug fix
        assert processed["stats"]["holding_registers_max_addr"] == 304, (
            "HR MAX_ADDR should be 304 (303 + 2 - 1) for uint32 at address 303"
        )
        assert processed["stats"]["input_registers_max_addr"] == 104, (
            "IR MAX_ADDR should be 104 (103 + 2 - 1) for uint32 at address 103"
        )


class TestHelperFunctions:
    """Tests for helper functions in ModbusCodeGenerator."""

    def test_to_upper_snake_case(self):
        """Test conversion to UPPER_SNAKE_CASE."""
        assert ModbusCodeGenerator._to_upper_snake_case("deviceId") == "DEVICE_ID"
        assert (
            ModbusCodeGenerator._to_upper_snake_case("firmwareMajor")
            == "FIRMWARE_MAJOR"
        )
        assert ModbusCodeGenerator._to_upper_snake_case("simple") == "SIMPLE"
        assert ModbusCodeGenerator._to_upper_snake_case("ABC") == "ABC"

    def test_to_camel_case(self):
        """Test conversion to CamelCase."""
        assert ModbusCodeGenerator._to_camel_case("device_id") == "DeviceId"
        assert ModbusCodeGenerator._to_camel_case("firmware_major") == "FirmwareMajor"
        assert ModbusCodeGenerator._to_camel_case("simple") == "Simple"


class TestStatisticsCalculation:
    """Tests for statistics calculation in preprocessing."""

    @pytest.fixture
    def generator(self):
        """Create a ModbusCodeGenerator instance."""
        template_dir = (
            Path(__file__).parent.parent.parent
            / "tools"
            / "modbus_codegen"
            / "templates"
        )
        return ModbusCodeGenerator(template_dir=template_dir)

    def test_register_counts(self, generator):
        """Test that register counts are calculated correctly."""
        config = {
            "device": {"name": "test_device"},
            "registers": {
                "coils": [{"name": "c1", "address": 0}, {"name": "c2", "address": 1}],
                "discrete_inputs": [{"name": "di1", "address": 0}],
                "holding_registers": [
                    {"name": "hr1", "address": 0},
                    {"name": "hr2", "address": 1},
                    {"name": "hr3", "address": 2},
                ],
                "input_registers": [
                    {"name": "ir1", "address": 0},
                    {"name": "ir2", "address": 1},
                ],
            },
        }

        processed = generator._preprocess_config(config)

        assert processed["stats"]["num_coils"] == 2
        assert processed["stats"]["num_discrete_inputs"] == 1
        assert processed["stats"]["num_holding_registers"] == 3
        assert processed["stats"]["num_input_registers"] == 2

    def test_default_data_type_added(self, generator):
        """Test that default data_type is added to registers."""
        config = {
            "device": {"name": "test_device"},
            "registers": {
                "holding_registers": [
                    {"name": "reg1", "address": 0},  # No data_type
                ],
                "input_registers": [
                    {"name": "reg2", "address": 0},  # No data_type
                ],
            },
        }

        processed = generator._preprocess_config(config)

        # Check that data_type was added
        assert processed["registers"]["holding_registers"][0]["data_type"] == "uint16"
        assert processed["registers"]["input_registers"][0]["data_type"] == "uint16"

    def test_default_size_added(self, generator):
        """Test that default size is added to registers."""
        config = {
            "device": {"name": "test_device"},
            "registers": {
                "holding_registers": [
                    {"name": "reg1", "address": 0},  # No size
                ],
                "input_registers": [
                    {"name": "reg2", "address": 0},  # No size
                ],
            },
        }

        processed = generator._preprocess_config(config)

        # Check that size was added
        assert processed["registers"]["holding_registers"][0]["size"] == 1
        assert processed["registers"]["input_registers"][0]["size"] == 1


class TestHeaderOnlyGeneration:
    """Tests verifying header-only macro generation with zero RAM storage."""

    @pytest.fixture
    def generator(self):
        """Create a ModbusCodeGenerator instance."""
        template_dir = (
            Path(__file__).parent.parent.parent
            / "tools"
            / "modbus_codegen"
            / "templates"
        )
        return ModbusCodeGenerator(template_dir=template_dir)

    def test_generates_header_only_without_storage(self, generator, tmp_path):
        """Verify generate() emits macros header and doc, no .c or RAM structs."""
        config = {
            "device": {"name": "jerry_device", "slave_id": 1},
            "registers": {
                "coils": [{"name": "digital_output_0", "address": 0}],
                "discrete_inputs": [{"name": "digital_input_0", "address": 0}],
                "holding_registers": [
                    {
                        "name": "pwm_0_amplitude",
                        "address": 0,
                        "data_type": "uint16",
                    },
                    {
                        "name": "adc_0_scale_factor",
                        "address": 104,
                        "data_type": "float32",
                        "size": 2,
                        "persistent": True,
                    },
                ],
                "input_registers": [
                    {
                        "name": "adc_0_value",
                        "address": 0,
                        "data_type": "uint16",
                    },
                    {
                        "name": "app_build_number",
                        "address": 103,
                        "data_type": "uint32",
                        "size": 2,
                    },
                ],
            },
        }

        out_dir = tmp_path / "gen"
        doc_dir = tmp_path / "doc"
        generated = generator.generate(config, out_dir, doc_dir)

        header_path = out_dir / "jerry_device_registers.h"
        source_path = out_dir / "jerry_device_registers.c"
        doc_path = doc_dir / "jerry_device_register_map.txt"

        assert header_path.exists()
        assert doc_path.exists()
        assert not source_path.exists()
        assert generated == [header_path, doc_path]

        header = header_path.read_text(encoding="utf-8")
        assert "#define JERRY_DEVICE_COIL_DIGITAL_OUTPUT_0" in header
        assert "#define JERRY_DEVICE_DI_DIGITAL_INPUT_0" in header
        assert "#define JERRY_DEVICE_HR_PWM_0_AMPLITUDE" in header
        assert "#define JERRY_DEVICE_HR_ADC_0_SCALE_FACTOR_SIZE" in header
        assert "#define JERRY_DEVICE_IR_APP_BUILD_NUMBER_SIZE" in header
        assert "#define JERRY_DEVICE_IR_MAX_ADDR" in header

        for forbidden in (
            "jerry_device_coils_t",
            "jerry_device_discrete_inputs_t",
            "jerry_device_holding_registers_t",
            "jerry_device_input_registers_t",
            "jerry_nvm_t",
            "MODBUS_NVM_",
            "jerry_device_registers_init",
            "jerry_device_get_holding_registers",
        ):
            assert forbidden not in header

        # Numeric address values pinned to the synthetic config above
        assert re.search(r"JERRY_DEVICE_HR_ADC_0_SCALE_FACTOR\s+104U", header)
        assert re.search(r"JERRY_DEVICE_IR_APP_BUILD_NUMBER\s+103U", header)
        assert re.search(r"JERRY_DEVICE_HR_MAX_ADDR\s+105U", header)
        assert re.search(r"JERRY_DEVICE_IR_MAX_ADDR\s+104U", header)


class TestRealJerryConfigAddresses:
    """Pin the generator output to the real config/jerry_registers.json."""

    @pytest.fixture
    def generator(self):
        """Create a ModbusCodeGenerator instance."""
        template_dir = (
            Path(__file__).parent.parent.parent
            / "tools"
            / "modbus_codegen"
            / "templates"
        )
        return ModbusCodeGenerator(template_dir=template_dir)

    @pytest.fixture
    def real_config(self):
        """Load the actual config/jerry_registers.json from the repo."""
        config_path = (
            Path(__file__).parent.parent.parent / "config" / "jerry_registers.json"
        )
        assert config_path.exists(), f"missing real config: {config_path}"
        return json.loads(config_path.read_text(encoding="utf-8"))

    def test_real_jerry_config_max_addrs(self, generator, real_config):
        """_preprocess_config on the real config must match the JSON itself."""
        processed = generator._preprocess_config(real_config)
        stats = processed["stats"]
        regs = real_config["registers"]

        # Derive expected max addresses from the real JSON, not hardcoded
        def max_addr(items):
            return max(r["address"] + r.get("size", 1) - 1 for r in items)

        assert stats["holding_registers_max_addr"] == max_addr(
            regs["holding_registers"]
        )
        assert stats["input_registers_max_addr"] == max_addr(regs["input_registers"])
        assert stats["coils_max_addr"] == max_addr(regs["coils"])
        assert stats["discrete_inputs_max_addr"] == max_addr(regs["discrete_inputs"])

        # And pin the concrete known values for the current config
        assert stats["holding_registers_max_addr"] == 308
        assert stats["input_registers_max_addr"] == 104
        assert stats["coils_max_addr"] == 32
        assert stats["discrete_inputs_max_addr"] == 7

    def test_real_config_generated_header_addresses(
        self, generator, real_config, tmp_path
    ):
        """Generated header defines must carry the real numeric addresses."""
        out_dir = tmp_path / "gen"
        doc_dir = tmp_path / "doc"
        generator.generate(real_config, out_dir, doc_dir)

        header_path = out_dir / "jerry_device_registers.h"
        assert header_path.exists()
        header = header_path.read_text(encoding="utf-8")

        regs = real_config["registers"]
        hr = {r["name"]: r for r in regs["holding_registers"]}
        ir = {r["name"]: r for r in regs["input_registers"]}
        coils = regs["coils"]
        dis = regs["discrete_inputs"]

        # A few concrete `= <addr>U` define values derived from the real JSON
        assert re.search(
            rf"JERRY_DEVICE_HR_ADC_0_SCALE_FACTOR\s+{hr['adc_0_scale_factor']['address']}U",
            header,
        )
        assert re.search(
            rf"JERRY_DEVICE_HR_APP_BUILD_NUMBER\s+{hr['app_build_number']['address']}U",
            header,
        )
        assert re.search(
            rf"JERRY_DEVICE_IR_APP_BUILD_NUMBER\s+{ir['app_build_number']['address']}U",
            header,
        )
        assert re.search(
            rf"JERRY_DEVICE_COIL_{coils[-1]['name'].upper()}\s+{coils[-1]['address']}U",
            header,
        )
        assert re.search(
            rf"JERRY_DEVICE_DI_{dis[-1]['name'].upper()}\s+{dis[-1]['address']}U",
            header,
        )

        # Range defines pinned to the real config values
        assert re.search(r"JERRY_DEVICE_HR_MAX_ADDR\s+308U", header)
        assert re.search(r"JERRY_DEVICE_IR_MAX_ADDR\s+104U", header)
        assert re.search(r"JERRY_DEVICE_COIL_MAX_ADDR\s+32U", header)
        assert re.search(r"JERRY_DEVICE_DI_MAX_ADDR\s+7U", header)
