"""Modbus Discrete Inputs Integration Tests (FC02).

Covers all 8 discrete inputs declared in config/jerry_registers.json:
  - 0..7 digital_input_0..7 (read-only bits)
  - Consistency with coil mirrors at addresses 16..23
  - Out-of-range address error handling
"""

import pytest
from test_config import (
    COIL_DI_START,
    DI_COUNT,
    DI_MAX_ADDR,
    DI_START,
    REG_MAP,
)

ALL_DISCRETE_INPUTS = REG_MAP.all_discrete_inputs()


@pytest.mark.hardware
class TestReadDiscreteInputs:
    """Tests for Read Discrete Inputs (FC02)."""

    @pytest.mark.parametrize(
        "di",
        ALL_DISCRETE_INPUTS,
        ids=[f"{d['address']}_{d['name']}" for d in ALL_DISCRETE_INPUTS],
    )
    def test_read_each_discrete_input(self, modbus_client, unit_id, di):
        """Every discrete input (0..7) is readable individually via FC02."""
        result = modbus_client.read_discrete_inputs(
            address=di["address"], count=1, device_id=unit_id
        )
        assert not result.isError(), (
            f"Read DI {di['name']}@{di['address']} failed: {result}"
        )
        assert len(result.bits) >= 1
        assert result.bits[0] in (True, False)

    def test_read_all_discrete_inputs_bulk(self, modbus_client, unit_id):
        """All 8 discrete inputs (0..7) can be read in a single FC02 request."""
        result = modbus_client.read_discrete_inputs(
            address=DI_START, count=DI_COUNT, device_id=unit_id
        )
        assert not result.isError(), f"Bulk DI read failed: {result}"
        assert len(result.bits) >= DI_COUNT

    def test_discrete_inputs_match_coil_mirrors(self, modbus_client, unit_id):
        """FC02 discrete inputs (0..7) match FC01 coil mirrors (16..23)."""
        di_res = modbus_client.read_discrete_inputs(
            address=DI_START, count=DI_COUNT, device_id=unit_id
        )
        coil_res = modbus_client.read_coils(
            address=COIL_DI_START, count=DI_COUNT, device_id=unit_id
        )
        assert not di_res.isError()
        assert not coil_res.isError()
        assert list(di_res.bits[:DI_COUNT]) == list(coil_res.bits[:DI_COUNT])

    @pytest.mark.parametrize(
        "addr,count",
        [
            (DI_MAX_ADDR + 1, 1),
            (DI_START, DI_COUNT + 1),
            (65535, 1),
        ],
        ids=["past_max", "span_past_max", "addr_65535"],
    )
    def test_read_discrete_input_invalid_address(
        self, modbus_client, unit_id, addr, count
    ):
        """Out-of-range FC02 requests return a Modbus exception."""
        result = modbus_client.read_discrete_inputs(
            address=addr, count=count, device_id=unit_id
        )
        assert result.isError()
