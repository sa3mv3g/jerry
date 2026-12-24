"""Modbus Coils Integration Tests (FC01, FC05, FC15).

Covers all 31 coils declared in config/jerry_registers.json:
  - 0..15  digital_output_0..15 (read/write)
  - 16..23 digital_input_0..7   (read-only mirrors of discrete inputs)
  - 24..27 pwm_0..3_enable      (read/write)
  - 30     rtc_commit           (read/write action coil)
  - 31     sntp_commit          (read/write action coil)
  - 32     ext_circuit_en       (read/write)
  - 28..29 gap addresses        (must return Illegal Data Address)
"""

import pytest
from test_config import (
    COIL_DI_COUNT,
    COIL_DI_START,
    COIL_DO_COUNT,
    COIL_DO_START,
    COIL_EXT_CIRCUIT_EN,
    COIL_MAX_ADDR,
    COIL_PWM_EN_COUNT,
    COIL_PWM_EN_START,
    COIL_RTC_COMMIT,
    COIL_SNTP_COMMIT,
    REG_MAP,
)

ALL_COILS = REG_MAP.all_coils()
DO_COILS = [c for c in ALL_COILS if c.get("group") == "digital_outputs"]
DI_COILS = [c for c in ALL_COILS if c.get("group") == "digital_inputs"]
PWM_EN_COILS = [c for c in ALL_COILS if c.get("group") == "pwm_control"]


@pytest.mark.hardware
class TestReadCoils:
    """Tests for Read Coils (FC01) across every defined coil."""

    @pytest.mark.parametrize(
        "coil",
        ALL_COILS,
        ids=[f"{c['address']}_{c['name']}" for c in ALL_COILS],
    )
    def test_read_each_defined_coil(self, modbus_client, unit_id, coil):
        """Every coil defined in jerry_registers.json is readable via FC01."""
        result = modbus_client.read_coils(
            address=coil["address"], count=1, device_id=unit_id
        )
        assert not result.isError(), (
            f"Read coil {coil['name']}@{coil['address']} failed: {result}"
        )
        assert len(result.bits) >= 1
        assert result.bits[0] in (True, False)

    @pytest.mark.parametrize(
        "start,count,label",
        [
            (COIL_DO_START, COIL_DO_COUNT, "digital_outputs_0_15"),
            (COIL_DI_START, COIL_DI_COUNT, "digital_inputs_16_23"),
            (COIL_PWM_EN_START, COIL_PWM_EN_COUNT, "pwm_enables_24_27"),
            (COIL_DO_START, 28, "contiguous_0_27"),
            (COIL_RTC_COMMIT, 3, "control_coils_30_32"),
        ],
    )
    def test_read_contiguous_coil_ranges(
        self, modbus_client, unit_id, start, count, label
    ):
        """Contiguous coil blocks can be read in a single FC01 request."""
        result = modbus_client.read_coils(
            address=start, count=count, device_id=unit_id
        )
        assert not result.isError(), f"Read range {label} failed: {result}"
        assert len(result.bits) >= count

    @pytest.mark.parametrize(
        "addr",
        [28, 29, COIL_MAX_ADDR + 1, 65535],
        ids=["gap_28", "gap_29", "past_max", "addr_65535"],
    )
    def test_read_coil_invalid_or_gap_address(
        self, modbus_client, unit_id, addr
    ):
        """Reading gap or out-of-range coil addresses returns an exception."""
        result = modbus_client.read_coils(
            address=addr, count=1, device_id=unit_id
        )
        assert result.isError(), f"Expected error reading coil {addr}"

    def test_read_coils_spanning_gap_rejected(self, modbus_client, unit_id):
        """Reading across the 28..29 address gap returns an exception."""
        result = modbus_client.read_coils(
            address=27, count=4, device_id=unit_id
        )
        assert result.isError()


@pytest.mark.hardware
class TestWriteSingleCoil:
    """Tests for Write Single Coil (FC05) across all writable & RO coils."""

    @pytest.mark.parametrize(
        "coil",
        DO_COILS,
        ids=[f"{c['address']}_{c['name']}" for c in DO_COILS],
    )
    def test_write_each_digital_output(self, modbus_client, unit_id, coil):
        """All 16 digital output coils (0..15) toggle ON/OFF and read back."""
        addr = coil["address"]
        orig = modbus_client.read_coils(
            address=addr, count=1, device_id=unit_id
        )
        assert not orig.isError()
        initial_val = bool(orig.bits[0])

        try:
            for val in (True, False):
                res = modbus_client.write_coil(
                    address=addr, value=val, device_id=unit_id
                )
                assert not res.isError(), f"Write {coil['name']}={val}: {res}"
                rb = modbus_client.read_coils(
                    address=addr, count=1, device_id=unit_id
                )
                assert not rb.isError()
                assert bool(rb.bits[0]) is val
        finally:
            modbus_client.write_coil(
                address=addr, value=initial_val, device_id=unit_id
            )

    @pytest.mark.parametrize(
        "coil",
        PWM_EN_COILS,
        ids=[f"{c['address']}_{c['name']}" for c in PWM_EN_COILS],
    )
    def test_write_each_pwm_enable(self, modbus_client, unit_id, coil):
        """All 4 PWM enable coils (24..27) toggle ON/OFF and read back."""
        addr = coil["address"]
        orig = modbus_client.read_coils(
            address=addr, count=1, device_id=unit_id
        )
        assert not orig.isError()
        initial_val = bool(orig.bits[0])

        try:
            for val in (True, False):
                res = modbus_client.write_coil(
                    address=addr, value=val, device_id=unit_id
                )
                assert not res.isError(), f"Write {coil['name']}={val}: {res}"
                rb = modbus_client.read_coils(
                    address=addr, count=1, device_id=unit_id
                )
                assert not rb.isError()
                assert bool(rb.bits[0]) is val
        finally:
            modbus_client.write_coil(
                address=addr, value=initial_val, device_id=unit_id
            )

    def test_write_ext_circuit_en(self, modbus_client, unit_id):
        """External circuit enable coil (32) toggles ON/OFF and reads back."""
        orig = modbus_client.read_coils(
            address=COIL_EXT_CIRCUIT_EN, count=1, device_id=unit_id
        )
        assert not orig.isError()
        initial_val = bool(orig.bits[0])

        try:
            for val in (True, False):
                res = modbus_client.write_coil(
                    address=COIL_EXT_CIRCUIT_EN, value=val, device_id=unit_id
                )
                assert not res.isError()
                rb = modbus_client.read_coils(
                    address=COIL_EXT_CIRCUIT_EN, count=1, device_id=unit_id
                )
                assert not rb.isError()
                assert bool(rb.bits[0]) is val
        finally:
            modbus_client.write_coil(
                address=COIL_EXT_CIRCUIT_EN,
                value=initial_val,
                device_id=unit_id,
            )

    @pytest.mark.parametrize(
        "addr,name",
        [
            (COIL_RTC_COMMIT, "rtc_commit"),
            (COIL_SNTP_COMMIT, "sntp_commit"),
        ],
    )
    def test_write_commit_coils_false(self, modbus_client, unit_id, addr, name):
        """Writing False to rtc_commit (30) / sntp_commit (31) succeeds."""
        res = modbus_client.write_coil(
            address=addr, value=False, device_id=unit_id
        )
        assert not res.isError(), f"Write {name}=False failed: {res}"
        rb = modbus_client.read_coils(address=addr, count=1, device_id=unit_id)
        assert not rb.isError()
        assert rb.bits[0] is False

    @pytest.mark.parametrize(
        "coil",
        DI_COILS,
        ids=[f"{c['address']}_{c['name']}" for c in DI_COILS],
    )
    def test_write_read_only_digital_input_coil_rejected(
        self, modbus_client, unit_id, coil
    ):
        """Writing to read-only digital input mirror coils (16..23) fails."""
        res = modbus_client.write_coil(
            address=coil["address"], value=True, device_id=unit_id
        )
        assert res.isError(), (
            f"Expected write error for read-only coil {coil['name']}"
        )

    @pytest.mark.parametrize(
        "addr",
        [28, 29, COIL_MAX_ADDR + 1, 65535],
        ids=["gap_28", "gap_29", "past_max", "addr_65535"],
    )
    def test_write_single_coil_invalid_address(
        self, modbus_client, unit_id, addr
    ):
        """Writing to gap or out-of-range coil addresses returns an error."""
        res = modbus_client.write_coil(
            address=addr, value=True, device_id=unit_id
        )
        assert res.isError()


@pytest.mark.hardware
class TestWriteMultipleCoils:
    """Tests for Write Multiple Coils (FC15)."""

    @pytest.mark.parametrize(
        "pattern",
        [
            [True] * COIL_DO_COUNT,
            [False] * COIL_DO_COUNT,
            [i % 2 == 0 for i in range(COIL_DO_COUNT)],
            [i % 2 == 1 for i in range(COIL_DO_COUNT)],
        ],
        ids=["all_on", "all_off", "alternating", "inverse_alternating"],
    )
    def test_write_all_16_digital_outputs_patterns(
        self, modbus_client, unit_id, pattern
    ):
        """FC15 writes all 16 digital outputs (0..15) and reads back cleanly."""
        try:
            res = modbus_client.write_coils(
                address=COIL_DO_START, values=pattern, device_id=unit_id
            )
            assert not res.isError(), f"FC15 DO write failed: {res}"
            rb = modbus_client.read_coils(
                address=COIL_DO_START, count=COIL_DO_COUNT, device_id=unit_id
            )
            assert not rb.isError()
            assert list(rb.bits[:COIL_DO_COUNT]) == pattern
        finally:
            modbus_client.write_coils(
                address=COIL_DO_START,
                values=[False] * COIL_DO_COUNT,
                device_id=unit_id,
            )

    def test_write_all_4_pwm_enables(self, modbus_client, unit_id):
        """FC15 writes all 4 PWM enable coils (24..27) and reads back."""
        pattern = [True, False, True, False]
        try:
            res = modbus_client.write_coils(
                address=COIL_PWM_EN_START, values=pattern, device_id=unit_id
            )
            assert not res.isError()
            rb = modbus_client.read_coils(
                address=COIL_PWM_EN_START,
                count=COIL_PWM_EN_COUNT,
                device_id=unit_id,
            )
            assert not rb.isError()
            assert list(rb.bits[:COIL_PWM_EN_COUNT]) == pattern
        finally:
            modbus_client.write_coils(
                address=COIL_PWM_EN_START,
                values=[False] * COIL_PWM_EN_COUNT,
                device_id=unit_id,
            )

    def test_write_multiple_coils_invalid_address(self, modbus_client, unit_id):
        """FC15 to out-of-range or gap-spanning addresses returns an error."""
        res_oob = modbus_client.write_coils(
            address=65530, values=[True, False, True], device_id=unit_id
        )
        assert res_oob.isError()

        res_gap = modbus_client.write_coils(
            address=27, values=[False, False, False], device_id=unit_id
        )
        assert res_gap.isError()
