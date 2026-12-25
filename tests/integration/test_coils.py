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
DO_COILS = [
    c
    for c in ALL_COILS
    if c.get("group") == "digital_outputs" and c["name"].startswith("digital_output")
]
# ext_circuit_en shares the digital_outputs group but is NOT a 16-channel DO
# coil; it is covered separately by test_write_ext_circuit_en.
EXT_CIRCUIT_COIL = [
    c
    for c in ALL_COILS
    if c.get("group") == "digital_outputs"
    and not c["name"].startswith("digital_output")
]
DI_COILS = [c for c in ALL_COILS if c.get("group") == "digital_inputs"]
PWM_EN_COILS = [c for c in ALL_COILS if c.get("group") == "pwm_control"]

# Modbus exception codes returned by the firmware
# (application/src/modbus_device_callbacks.c):
#   0x02 ILLEGAL_DATA_ADDRESS - gap/unknown coil address (default cases)
#   0x04 SLAVE_DEVICE_FAILURE - DO write fails when the I2C expander is absent
EXC_ILLEGAL_DATA_ADDRESS = 0x02
EXC_SLAVE_DEVICE_FAILURE = 0x04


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
        # pymodbus pads the returned bit array to a whole number of bytes.
        assert len(result.bits) % 8 == 0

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
        result = modbus_client.read_coils(address=start, count=count, device_id=unit_id)
        assert not result.isError(), f"Read range {label} failed: {result}"
        assert len(result.bits) >= count

    @pytest.mark.parametrize(
        "addr",
        [28, 29, COIL_MAX_ADDR + 1, 65535],
        ids=["gap_28", "gap_29", "past_max", "addr_65535"],
    )
    def test_read_coil_invalid_or_gap_address(self, modbus_client, unit_id, addr):
        """Gap/out-of-range coil reads return ILLEGAL_DATA_ADDRESS (0x02)."""
        result = modbus_client.read_coils(address=addr, count=1, device_id=unit_id)
        assert result.isError(), f"Expected error reading coil {addr}"
        assert result.exception_code == EXC_ILLEGAL_DATA_ADDRESS, (
            f"Expected exception 0x02 reading coil {addr}, got {result}"
        )

    def test_read_coils_spanning_gap_rejected(self, modbus_client, unit_id):
        """Reading across the 28..29 gap returns ILLEGAL_DATA_ADDRESS (0x02)."""
        result = modbus_client.read_coils(address=27, count=4, device_id=unit_id)
        assert result.isError()
        assert result.exception_code == EXC_ILLEGAL_DATA_ADDRESS, (
            f"Expected exception 0x02 for gap-spanning read, got {result}"
        )


@pytest.mark.hardware
class TestWriteSingleCoil:
    """Tests for Write Single Coil (FC05) across all writable & RO coils."""

    @pytest.mark.parametrize(
        "coil",
        DO_COILS + EXT_CIRCUIT_COIL,
        ids=[f"{c['address']}_{c['name']}" for c in DO_COILS + EXT_CIRCUIT_COIL],
    )
    def test_write_each_digital_output(self, modbus_client, unit_id, coil):
        """DO coils (0..15): a state-changing write is rejected with Slave
        Device Failure (0x04) when the I2C expander is not connected in the
        current HW constraint; a no-change write (matches the shadow
        register) succeeds without touching the hardware.

        ext_circuit_en (coil 32) shares the digital_outputs group but is not
        an expander channel — it toggles freely via the data pool."""
        addr = coil["address"]
        is_do_channel = coil["name"].startswith("digital_output")
        orig = modbus_client.read_coils(address=addr, count=1, device_id=unit_id)
        assert not orig.isError()
        initial_val = bool(orig.bits[0])

        try:
            res = modbus_client.write_coil(
                address=addr, value=not initial_val, device_id=unit_id
            )
            if is_do_channel:
                # I2C expander not connected in current HW constraint: the
                # firmware rejects the write at the BSP layer -> 0x04
                # (DigitalOutput_SetChannel returns non-BSP_OK, mapped to
                # MODBUS_EXCEPTION_SLAVE_DEVICE_FAILURE).
                assert res.isError() and res.exception_code == (
                    EXC_SLAVE_DEVICE_FAILURE
                ), f"Expected exception 0x04 writing {coil['name']}: {res}"
                rb = modbus_client.read_coils(address=addr, count=1, device_id=unit_id)
                assert not rb.isError()
                assert bool(rb.bits[0]) is initial_val
            else:
                assert not res.isError(), (
                    f"Write {coil['name']}={not initial_val}: {res}"
                )
                rb = modbus_client.read_coils(address=addr, count=1, device_id=unit_id)
                assert not rb.isError()
                assert bool(rb.bits[0]) is (not initial_val)

            res_ok = modbus_client.write_coil(
                address=addr, value=initial_val, device_id=unit_id
            )
            assert not res_ok.isError(), (
                f"No-change write {coil['name']}={initial_val}: {res_ok}"
            )
        finally:
            restore = modbus_client.write_coil(
                address=addr, value=initial_val, device_id=unit_id
            )
            assert not restore.isError(), (
                f"Restore write {coil['name']}={initial_val}: {restore}"
            )

    @pytest.mark.parametrize(
        "coil",
        PWM_EN_COILS,
        ids=[f"{c['address']}_{c['name']}" for c in PWM_EN_COILS],
    )
    def test_write_each_pwm_enable(self, modbus_client, unit_id, coil):
        """All 4 PWM enable coils (24..27) toggle ON/OFF and read back."""
        addr = coil["address"]
        orig = modbus_client.read_coils(address=addr, count=1, device_id=unit_id)
        assert not orig.isError()
        initial_val = bool(orig.bits[0])

        try:
            for val in (True, False):
                res = modbus_client.write_coil(
                    address=addr, value=val, device_id=unit_id
                )
                assert not res.isError(), f"Write {coil['name']}={val}: {res}"
                rb = modbus_client.read_coils(address=addr, count=1, device_id=unit_id)
                assert not rb.isError()
                assert bool(rb.bits[0]) is val
        finally:
            restore = modbus_client.write_coil(
                address=addr, value=initial_val, device_id=unit_id
            )
            assert not restore.isError(), (
                f"Restore write {coil['name']}={initial_val}: {restore}"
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
            restore = modbus_client.write_coil(
                address=COIL_EXT_CIRCUIT_EN,
                value=initial_val,
                device_id=unit_id,
            )
            assert not restore.isError(), (
                f"Restore write ext_circuit_en={initial_val}: {restore}"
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
        res = modbus_client.write_coil(address=addr, value=False, device_id=unit_id)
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
        """Writing to read-only DI mirror coils (16..23) fails with 0x02."""
        res = modbus_client.write_coil(
            address=coil["address"], value=True, device_id=unit_id
        )
        assert res.isError(), f"Expected write error for read-only coil {coil['name']}"
        assert res.exception_code == EXC_ILLEGAL_DATA_ADDRESS, (
            f"Expected exception 0x02 for read-only coil {coil['name']}, got {res}"
        )

    @pytest.mark.parametrize(
        "addr",
        [28, 29, COIL_MAX_ADDR + 1, 65535],
        ids=["gap_28", "gap_29", "past_max", "addr_65535"],
    )
    def test_write_single_coil_invalid_address(self, modbus_client, unit_id, addr):
        """Gap/out-of-range coil writes return ILLEGAL_DATA_ADDRESS (0x02)."""
        res = modbus_client.write_coil(address=addr, value=True, device_id=unit_id)
        assert res.isError()
        assert res.exception_code == EXC_ILLEGAL_DATA_ADDRESS, (
            f"Expected exception 0x02 writing coil {addr}, got {res}"
        )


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
        """FC15 to the DO block (0..15): with the I2C expander not connected
        in the current HW constraint, any pattern that changes the shadow
        register is rejected with exception 0x04; a pattern identical to
        the current state succeeds (no hardware access needed)."""
        orig = modbus_client.read_coils(
            address=COIL_DO_START, count=COIL_DO_COUNT, device_id=unit_id
        )
        assert not orig.isError()
        orig_bits = [bool(b) for b in orig.bits[:COIL_DO_COUNT]]

        # Snapshot the pattern: pymodbus pads the values list in place to a
        # whole byte, which would otherwise mutate `pattern` itself.
        pattern = [bool(p) for p in pattern]
        try:
            res = modbus_client.write_coils(
                address=COIL_DO_START, values=list(pattern), device_id=unit_id
            )
            if pattern == orig_bits:
                assert not res.isError(), f"FC15 no-change write failed: {res}"
            else:
                # I2C expander not connected in current HW constraint.
                assert res.isError() and res.exception_code == (
                    EXC_SLAVE_DEVICE_FAILURE
                ), f"Expected exception 0x04 for FC15 pattern, got {res}"
            rb = modbus_client.read_coils(
                address=COIL_DO_START, count=COIL_DO_COUNT, device_id=unit_id
            )
            assert not rb.isError()
            expected = pattern if pattern == orig_bits else orig_bits
            got_bits = [bool(b) for b in rb.bits]
            assert got_bits[:COIL_DO_COUNT] == expected, (
                f"DO readback {got_bits} != expected {expected}"
            )
        finally:
            restore = modbus_client.write_coils(
                address=COIL_DO_START,
                values=orig_bits,
                device_id=unit_id,
            )
            assert not restore.isError(), f"FC15 DO restore failed: {restore}"

    def test_write_all_4_pwm_enables(self, modbus_client, unit_id):
        """FC15 writes all 4 PWM enable coils (24..27) and reads back."""
        pattern = [True, False, True, False]
        orig = modbus_client.read_coils(
            address=COIL_PWM_EN_START, count=COIL_PWM_EN_COUNT, device_id=unit_id
        )
        assert not orig.isError()
        orig_bits = [bool(b) for b in orig.bits[:COIL_PWM_EN_COUNT]]
        try:
            # Pass a copy: pymodbus pads the values list in place to a whole
            # byte, which would otherwise mutate `pattern` itself.
            res = modbus_client.write_coils(
                address=COIL_PWM_EN_START, values=list(pattern), device_id=unit_id
            )
            assert not res.isError()
            rb = modbus_client.read_coils(
                address=COIL_PWM_EN_START,
                count=COIL_PWM_EN_COUNT,
                device_id=unit_id,
            )
            assert not rb.isError()
            # pymodbus pads bits to a whole byte; compare only the first
            # COIL_PWM_EN_COUNT entries against the written pattern.
            got_bits = [bool(b) for b in rb.bits]
            assert got_bits[:COIL_PWM_EN_COUNT] == pattern, (
                f"PWM-en readback {got_bits} != pattern {pattern}"
            )
        finally:
            restore = modbus_client.write_coils(
                address=COIL_PWM_EN_START,
                values=orig_bits,
                device_id=unit_id,
            )
            assert not restore.isError(), f"FC15 PWM-en restore failed: {restore}"

    def test_write_multiple_coils_invalid_address(self, modbus_client, unit_id):
        """FC15 to out-of-range or gap-spanning addresses returns 0x02."""
        res_oob = modbus_client.write_coils(
            address=65530, values=[True, False, True], device_id=unit_id
        )
        assert res_oob.isError()
        assert res_oob.exception_code == EXC_ILLEGAL_DATA_ADDRESS, (
            f"Expected exception 0x02 for FC15 out-of-range, got {res_oob}"
        )

        res_gap = modbus_client.write_coils(
            address=27, values=[False, False, False], device_id=unit_id
        )
        assert res_gap.isError()
        assert res_gap.exception_code == EXC_ILLEGAL_DATA_ADDRESS, (
            f"Expected exception 0x02 for FC15 gap-spanning, got {res_gap}"
        )
