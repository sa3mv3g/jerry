"""Modbus Holding Registers Integration Tests (FC03, FC06, FC16).

Covers all 40 holding registers declared in config/jerry_registers.json:
  - 0..7     pwm_0..3_amplitude / pwm_0..3_phase (with bounds checks)
  - 100..103 adc_0..3_value                      (read-only mirrors)
  - 104..127 adc_0..3 scale_factor/offset/dead_zone (float32, 2 regs each)
  - 128..129 key1 / key2                         (write-only unlock sequence)
  - 200..201 system_tick_low / high              (read-only monotonic counter)
  - 210..215 rtc_year..second                    (with bounds + rtc_commit)
  - 300..304 app_version_major..app_build_number (read-only silent-ignore)
  - 305..306 sntp_server_ip                      (uint32, 2 regs)
  - 307..308 last_operation_info                 (uint32, 2 regs)
  - Address gaps and out-of-range checks
"""

import time

import pytest
from register_map import (
    pack_float32_to_registers,
    pack_uint32_to_registers,
    unpack_registers_to_float32,
    unpack_registers_to_uint32,
)
from test_config import (
    COIL_RTC_COMMIT,
    HR_ADC_0_VALUE,
    HR_APP_BUILD_NUMBER,
    HR_APP_BUILD_NUMBER_SIZE,
    HR_APP_VERSION_MAJOR,
    HR_APP_VERSION_MINOR,
    HR_APP_VERSION_PATCH,
    HR_LAST_OPERATION_INFO,
    HR_LAST_OPERATION_INFO_SIZE,
    HR_MAX_ADDR,
    HR_PWM_0_AMPLITUDE,
    HR_PWM_0_PHASE,
    HR_PWM_1_AMPLITUDE,
    HR_PWM_1_PHASE,
    HR_PWM_2_AMPLITUDE,
    HR_PWM_2_PHASE,
    HR_PWM_3_AMPLITUDE,
    HR_PWM_3_PHASE,
    HR_RTC_DAY,
    HR_RTC_HOUR,
    HR_RTC_MINUTE,
    HR_RTC_MONTH,
    HR_RTC_SECOND,
    HR_RTC_YEAR,
    HR_SNTP_SERVER_IP,
    HR_SNTP_SERVER_IP_SIZE,
    HR_SYSTEM_TICK_LOW,
    REG_MAP,
)

ALL_HOLDING_REGS = REG_MAP.all_holding_registers()
READABLE_HOLDING_REGS = [
    r for r in ALL_HOLDING_REGS if r["name"] not in ("key1", "key2")
]
PWM_AMP_REGS = [
    HR_PWM_0_AMPLITUDE,
    HR_PWM_1_AMPLITUDE,
    HR_PWM_2_AMPLITUDE,
    HR_PWM_3_AMPLITUDE,
]
PWM_PHASE_REGS = [
    HR_PWM_0_PHASE,
    HR_PWM_1_PHASE,
    HR_PWM_2_PHASE,
    HR_PWM_3_PHASE,
]
ADC_CAL_GROUPS = [(ch, REG_MAP.hr(f"adc_{ch}_scale_factor")) for ch in range(4)]
ADC_CHANNEL_COUNT = 4
FLOAT_TOL = 1e-5
RTC_YEAR_MIN = 2000
RTC_YEAR_MAX = 2099
RTC_MONTH_MAX = 12
RTC_DAY_MAX = 31
RTC_HOUR_MAX = 23
RTC_MIN_SEC_MAX = 59
RTC_COMMIT_MAX_DRIFT_SEC = 5
VERSION_REG_COUNT = 5
EPOCH_MIN_2020 = 1_577_836_800
EPOCH_MAX_2100 = 4_102_444_800

# Modbus exception codes returned by the firmware
# (application/src/modbus_device_callbacks.c):
#   0x02 ILLEGAL_DATA_ADDRESS - gap/unknown HR address (default cases)
#   0x03 ILLEGAL_DATA_VALUE   - out-of-range value (PWM amp > 10000, phase
#                               not in 0..360/0xFFFF, RTC/scale bounds)
EXC_ILLEGAL_DATA_ADDRESS = 0x02
EXC_ILLEGAL_DATA_VALUE = 0x03


@pytest.mark.hardware
class TestReadAllHoldingRegisters:
    """Tests that every readable holding register in JSON responds to FC03."""

    @pytest.mark.parametrize(
        "reg",
        READABLE_HOLDING_REGS,
        ids=[f"{r['address']}_{r['name']}" for r in READABLE_HOLDING_REGS],
    )
    def test_read_each_holding_register(self, modbus_client, unit_id, reg):
        """Every readable holding register succeeds on FC03."""
        size = reg.get("size", 1)
        result = modbus_client.read_holding_registers(
            address=reg["address"], count=size, device_id=unit_id
        )
        assert not result.isError(), (
            f"Read HR {reg['name']}@{reg['address']} failed: {result}"
        )
        assert len(result.registers) == size

    @pytest.mark.parametrize(
        "addr,count",
        [
            (8, 1),
            (50, 1),
            (99, 1),
            (130, 1),
            (199, 1),
            (202, 1),
            (209, 1),
            (216, 1),
            (299, 1),
            (HR_MAX_ADDR + 1, 1),
            (65535, 1),
        ],
        ids=[
            "gap_8",
            "gap_50",
            "gap_99",
            "gap_130",
            "gap_199",
            "gap_202",
            "gap_209",
            "gap_216",
            "gap_299",
            "past_max",
            "addr_65535",
        ],
    )
    def test_read_gap_or_invalid_address_rejected(
        self, modbus_client, unit_id, addr, count
    ):
        """Gap/out-of-range HR reads return ILLEGAL_DATA_ADDRESS (0x02)."""
        result = modbus_client.read_holding_registers(
            address=addr, count=count, device_id=unit_id
        )
        assert result.isError()
        assert result.exception_code == EXC_ILLEGAL_DATA_ADDRESS, (
            f"Expected exception 0x02 reading HR {addr}x{count}, got {result}"
        )


@pytest.mark.hardware
class TestPwmHoldingRegisters:
    """Tests for PWM channels 0..3 amplitude and phase (HR 0..7)."""

    @pytest.mark.parametrize("ch,addr", enumerate(PWM_AMP_REGS))
    def test_pwm_amplitude_valid_values(self, modbus_client, unit_id, ch, addr):
        """Each PWM amplitude accepts 0..10000 and reads back accurately."""
        try:
            for val in (0, 2500, 5000, 10000):
                res = modbus_client.write_register(
                    address=addr, value=val, device_id=unit_id
                )
                assert not res.isError(), f"PWM{ch} amp={val} failed: {res}"
                rb = modbus_client.read_holding_registers(
                    address=addr, count=1, device_id=unit_id
                )
                assert not rb.isError()
                assert rb.registers[0] == val
        finally:
            restore = modbus_client.write_register(
                address=addr, value=0, device_id=unit_id
            )
            assert not restore.isError(), f"Restore PWM{ch} amp=0: {restore}"

    @pytest.mark.parametrize("ch,addr", enumerate(PWM_AMP_REGS))
    @pytest.mark.parametrize("bad_val", [10001, 65535])
    def test_pwm_amplitude_out_of_range_rejected(
        self, modbus_client, unit_id, ch, addr, bad_val
    ):
        """PWM amplitude > 10000 returns ILLEGAL_DATA_VALUE (0x03)."""
        res = modbus_client.write_register(
            address=addr, value=bad_val, device_id=unit_id
        )
        assert res.isError(), f"PWM{ch} accepted invalid amp {bad_val}"
        assert res.exception_code == EXC_ILLEGAL_DATA_VALUE, (
            f"Expected exception 0x03 for PWM{ch} amp={bad_val}, got {res}"
        )

    @pytest.mark.parametrize("ch,addr", enumerate(PWM_PHASE_REGS))
    def test_pwm_phase_valid_values(self, modbus_client, unit_id, ch, addr):
        """Each PWM phase accepts 0..360 and 65535 (Linear DC mode)."""
        try:
            for val in (0, 90, 180, 360, 0xFFFF):
                res = modbus_client.write_register(
                    address=addr, value=val, device_id=unit_id
                )
                assert not res.isError(), f"PWM{ch} phase={val} failed: {res}"
                rb = modbus_client.read_holding_registers(
                    address=addr, count=1, device_id=unit_id
                )
                assert not rb.isError()
                assert rb.registers[0] == val
        finally:
            restore = modbus_client.write_register(
                address=addr, value=0, device_id=unit_id
            )
            assert not restore.isError(), f"Restore PWM{ch} phase=0: {restore}"

    @pytest.mark.parametrize("ch,addr", enumerate(PWM_PHASE_REGS))
    @pytest.mark.parametrize("bad_val", [361, 1000, 65534])
    def test_pwm_phase_out_of_range_rejected(
        self, modbus_client, unit_id, ch, addr, bad_val
    ):
        """PWM phase in 361..65534 returns ILLEGAL_DATA_VALUE (0x03)."""
        res = modbus_client.write_register(
            address=addr, value=bad_val, device_id=unit_id
        )
        assert res.isError(), f"PWM{ch} accepted invalid phase {bad_val}"
        assert res.exception_code == EXC_ILLEGAL_DATA_VALUE, (
            f"Expected exception 0x03 for PWM{ch} phase={bad_val}, got {res}"
        )

    def test_pwm_all_channels_bulk_write_read(self, modbus_client, unit_id):
        """FC16 writes all 8 PWM registers (HR 0..7) and FC03 verifies them."""
        values = [1000, 0, 2000, 90, 3000, 180, 4000, 270]
        try:
            res = modbus_client.write_registers(
                address=HR_PWM_0_AMPLITUDE, values=values, device_id=unit_id
            )
            assert not res.isError(), f"Bulk PWM write failed: {res}"
            rb = modbus_client.read_holding_registers(
                address=HR_PWM_0_AMPLITUDE, count=8, device_id=unit_id
            )
            assert not rb.isError()
            assert rb.registers == values
        finally:
            restore = modbus_client.write_registers(
                address=HR_PWM_0_AMPLITUDE, values=[0] * 8, device_id=unit_id
            )
            assert not restore.isError(), f"Bulk PWM restore failed: {restore}"


@pytest.mark.hardware
class TestAdcHoldingRegisters:
    """Tests for ADC raw mirrors (HR 100..103) and calibration (104..127)."""

    def test_read_adc_raw_mirrors_bulk(self, modbus_client, unit_id):
        """Bulk FC03 read of ADC raw mirrors (HR 100..103) succeeds."""
        res = modbus_client.read_holding_registers(
            address=HR_ADC_0_VALUE, count=ADC_CHANNEL_COUNT, device_id=unit_id
        )
        assert not res.isError()
        assert len(res.registers) == ADC_CHANNEL_COUNT

    def test_write_adc_raw_mirror_rejected(self, modbus_client, unit_id):
        """ADC raw mirror writes (HR 100..103) return 0x02 (read-only)."""
        res = modbus_client.write_register(
            address=HR_ADC_0_VALUE, value=123, device_id=unit_id
        )
        assert res.isError()
        assert res.exception_code == EXC_ILLEGAL_DATA_ADDRESS, (
            f"Expected exception 0x02 writing ADC raw mirror, got {res}"
        )

    @pytest.mark.parametrize(
        "ch,scale_addr",
        ADC_CAL_GROUPS,
        ids=[f"adc_{ch}" for ch in range(4)],
    )
    def test_adc_calibration_ram_roundtrip(
        self, modbus_client, unit_id, ch, scale_addr
    ):
        """All 4 ADC calibration float triplets round-trip in RAM via FC16."""
        orig_res = modbus_client.read_holding_registers(
            address=scale_addr, count=6, device_id=unit_id
        )
        assert not orig_res.isError()
        orig_regs = list(orig_res.registers)

        test_scale = 2.5 + ch
        test_offset = -0.25 * (ch + 1)
        test_dead = 0.05 * (ch + 1)
        payload = (
            pack_float32_to_registers(test_scale)
            + pack_float32_to_registers(test_offset)
            + pack_float32_to_registers(test_dead)
        )

        try:
            w_res = modbus_client.write_registers(
                address=scale_addr, values=payload, device_id=unit_id
            )
            assert not w_res.isError(), f"ADC{ch} cal write failed: {w_res}"

            r_res = modbus_client.read_holding_registers(
                address=scale_addr, count=6, device_id=unit_id
            )
            assert not r_res.isError()
            got_scale = unpack_registers_to_float32(r_res.registers[0:2])
            got_offset = unpack_registers_to_float32(r_res.registers[2:4])
            got_dead = unpack_registers_to_float32(r_res.registers[4:6])

            assert abs(got_scale - test_scale) < FLOAT_TOL
            assert abs(got_offset - test_offset) < FLOAT_TOL
            assert abs(got_dead - test_dead) < FLOAT_TOL
        finally:
            restore = modbus_client.write_registers(
                address=scale_addr, values=orig_regs, device_id=unit_id
            )
            assert not restore.isError(), f"ADC{ch} cal restore failed: {restore}"

    @pytest.mark.parametrize(
        "bad_scale",
        [0.0, -1.0, 100.1, float("nan"), float("inf")],
        ids=["zero", "negative", "above_max", "nan", "inf"],
    )
    def test_adc_scale_factor_bounds_enforced(self, modbus_client, unit_id, bad_scale):
        """Data Pool rejects out-of-range/NaN/Inf scale factors (0x03)."""
        scale_addr = REG_MAP.hr("adc_0_scale_factor")
        regs = pack_float32_to_registers(bad_scale)
        res = modbus_client.write_registers(
            address=scale_addr, values=regs, device_id=unit_id
        )
        assert res.isError(), f"Expected rejection for scale={bad_scale}"
        assert res.exception_code == EXC_ILLEGAL_DATA_VALUE, (
            f"Expected exception 0x03 for scale={bad_scale}, got {res}"
        )


@pytest.mark.hardware
class TestSystemTickAndRtcRegisters:
    """Tests for system tick (HR 200..201) and RTC (HR 210..215)."""

    def test_system_tick_advances(self, modbus_client, unit_id):
        """System tick (HR 200..201) increases over time and is read-only."""
        r1 = modbus_client.read_holding_registers(
            address=HR_SYSTEM_TICK_LOW, count=2, device_id=unit_id
        )
        assert not r1.isError()
        tick1 = (r1.registers[1] << 16) | r1.registers[0]

        # Poll for up to 1 s until the tick advances (the tick only moves
        # when the firmware samples it, so a fixed sleep is racy).
        tick2 = tick1
        deadline = time.monotonic() + 1.0
        while tick2 <= tick1 and time.monotonic() < deadline:
            time.sleep(0.01)
            r2 = modbus_client.read_holding_registers(
                address=HR_SYSTEM_TICK_LOW, count=2, device_id=unit_id
            )
            assert not r2.isError()
            tick2 = (r2.registers[1] << 16) | r2.registers[0]
        assert tick2 > tick1, f"System tick did not advance within 1s (tick1={tick1})"

        # HR 200..201 are read-only mirrors: writes hit the default case.
        w_res = modbus_client.write_register(
            address=HR_SYSTEM_TICK_LOW, value=0, device_id=unit_id
        )
        assert w_res.isError()
        assert w_res.exception_code == EXC_ILLEGAL_DATA_ADDRESS, (
            f"Expected exception 0x02 writing system tick, got {w_res}"
        )

    def test_rtc_read_and_commit_roundtrip(self, modbus_client, unit_id):
        """RTC registers (HR 210..215) read valid fields and commit via coil."""
        orig = modbus_client.read_holding_registers(
            address=HR_RTC_YEAR, count=6, device_id=unit_id
        )
        assert not orig.isError()
        orig_regs = list(orig.registers)
        assert RTC_YEAR_MIN <= orig_regs[0] <= RTC_YEAR_MAX
        assert 1 <= orig_regs[1] <= RTC_MONTH_MAX
        assert 1 <= orig_regs[2] <= RTC_DAY_MAX
        assert 0 <= orig_regs[3] <= RTC_HOUR_MAX
        assert 0 <= orig_regs[4] <= RTC_MIN_SEC_MAX
        assert 0 <= orig_regs[5] <= RTC_MIN_SEC_MAX

        target = [2026, 6, 15, 12, 30, 0]
        try:
            w_res = modbus_client.write_registers(
                address=HR_RTC_YEAR, values=target, device_id=unit_id
            )
            assert not w_res.isError()
            c_res = modbus_client.write_coil(
                address=COIL_RTC_COMMIT, value=True, device_id=unit_id
            )
            assert not c_res.isError()

            rb = modbus_client.read_holding_registers(
                address=HR_RTC_YEAR, count=6, device_id=unit_id
            )
            assert not rb.isError()
            assert rb.registers[0:5] == target[0:5]
            assert 0 <= rb.registers[5] <= RTC_COMMIT_MAX_DRIFT_SEC
        finally:
            restore = modbus_client.write_registers(
                address=HR_RTC_YEAR, values=orig_regs, device_id=unit_id
            )
            assert not restore.isError(), f"RTC restore failed: {restore}"
            commit = modbus_client.write_coil(
                address=COIL_RTC_COMMIT, value=True, device_id=unit_id
            )
            assert not commit.isError(), f"RTC commit restore: {commit}"

    @pytest.mark.parametrize(
        "addr,bad_val",
        [
            (HR_RTC_YEAR, 1999),
            (HR_RTC_YEAR, 2100),
            (HR_RTC_MONTH, 0),
            (HR_RTC_MONTH, 13),
            (HR_RTC_DAY, 0),
            (HR_RTC_DAY, 32),
            (HR_RTC_HOUR, 24),
            (HR_RTC_MINUTE, 60),
            (HR_RTC_SECOND, 60),
        ],
    )
    def test_rtc_out_of_range_rejected(self, modbus_client, unit_id, addr, bad_val):
        """Out-of-range RTC writes return ILLEGAL_DATA_VALUE (0x03)."""
        res = modbus_client.write_register(
            address=addr, value=bad_val, device_id=unit_id
        )
        assert res.isError()
        assert res.exception_code == EXC_ILLEGAL_DATA_VALUE, (
            f"Expected exception 0x03 for RTC @{addr}={bad_val}, got {res}"
        )


@pytest.mark.hardware
class TestVersionSntpAndDiagRegisters:
    """Tests for version (300..304), SNTP IP (305..306), and diag (307..308)."""

    def test_read_all_version_registers(self, modbus_client, unit_id):
        """Bulk FC03 read of HR 300..304 returns valid version and epoch."""
        result = modbus_client.read_holding_registers(
            address=HR_APP_VERSION_MAJOR,
            count=VERSION_REG_COUNT,
            device_id=unit_id,
        )
        assert not result.isError()
        assert len(result.registers) == VERSION_REG_COUNT
        build_number = unpack_registers_to_uint32(result.registers[3:5])
        assert EPOCH_MIN_2020 < build_number < EPOCH_MAX_2100

    @pytest.mark.parametrize(
        "addr",
        [HR_APP_VERSION_MAJOR, HR_APP_VERSION_MINOR, HR_APP_VERSION_PATCH],
    )
    def test_write_version_silently_ignored(self, modbus_client, unit_id, addr):
        """Writing version registers succeeds without modifying their value.

        Note: jerry_registers.json marks HR 300..302 as read_only, but the
        firmware deliberately and silently ignores writes to them (returns
        MODBUS_EXCEPTION_NONE, see the explicit cases in
        modbus_cb_write_single_register) so bulk-write masters spanning these
        addresses do not fail. This spec mismatch is documented here; the
        test pins the actual firmware behavior.
        """
        before = modbus_client.read_holding_registers(
            address=addr, count=1, device_id=unit_id
        )
        assert not before.isError()
        w_res = modbus_client.write_register(
            address=addr, value=0xBEEF, device_id=unit_id
        )
        assert not w_res.isError()
        after = modbus_client.read_holding_registers(
            address=addr, count=1, device_id=unit_id
        )
        assert not after.isError()
        assert after.registers == before.registers

    def test_write_build_number_silently_ignored(self, modbus_client, unit_id):
        """Writing build number (303..304) succeeds without changing value."""
        before = modbus_client.read_holding_registers(
            address=HR_APP_BUILD_NUMBER,
            count=HR_APP_BUILD_NUMBER_SIZE,
            device_id=unit_id,
        )
        assert not before.isError()
        w_res = modbus_client.write_registers(
            address=HR_APP_BUILD_NUMBER,
            values=[0xDEAD, 0xBEEF],
            device_id=unit_id,
        )
        assert not w_res.isError()
        after = modbus_client.read_holding_registers(
            address=HR_APP_BUILD_NUMBER,
            count=HR_APP_BUILD_NUMBER_SIZE,
            device_id=unit_id,
        )
        assert not after.isError()
        assert after.registers == before.registers

    def test_sntp_server_ip_roundtrip_ram(self, modbus_client, unit_id):
        """SNTP server IP (305..306) round-trips asymmetric uint32 via FC16."""
        orig = modbus_client.read_holding_registers(
            address=HR_SNTP_SERVER_IP,
            count=HR_SNTP_SERVER_IP_SIZE,
            device_id=unit_id,
        )
        assert not orig.isError()
        orig_regs = list(orig.registers)

        test_ip = 0xC0A80164  # 192.168.1.100
        try:
            w_res = modbus_client.write_registers(
                address=HR_SNTP_SERVER_IP,
                values=pack_uint32_to_registers(test_ip),
                device_id=unit_id,
            )
            assert not w_res.isError()
            rb = modbus_client.read_holding_registers(
                address=HR_SNTP_SERVER_IP,
                count=HR_SNTP_SERVER_IP_SIZE,
                device_id=unit_id,
            )
            assert not rb.isError()
            assert unpack_registers_to_uint32(rb.registers) == test_ip
        finally:
            restore = modbus_client.write_registers(
                address=HR_SNTP_SERVER_IP, values=orig_regs, device_id=unit_id
            )
            assert not restore.isError(), f"SNTP IP restore failed: {restore}"

    def test_last_operation_info_roundtrip(self, modbus_client, unit_id):
        """Last operation info (307..308) round-trips asymmetric uint32."""
        test_val = 0x12345678
        w_res = modbus_client.write_registers(
            address=HR_LAST_OPERATION_INFO,
            values=pack_uint32_to_registers(test_val),
            device_id=unit_id,
        )
        assert not w_res.isError()
        rb = modbus_client.read_holding_registers(
            address=HR_LAST_OPERATION_INFO,
            count=HR_LAST_OPERATION_INFO_SIZE,
            device_id=unit_id,
        )
        assert not rb.isError()
        assert unpack_registers_to_uint32(rb.registers) == test_val

    def test_write_invalid_addresses_rejected(self, modbus_client, unit_id):
        """FC06/FC16 to invalid addresses return ILLEGAL_DATA_ADDRESS (0x02)."""
        res_fc06 = modbus_client.write_register(
            address=65535, value=100, device_id=unit_id
        )
        assert res_fc06.isError()
        assert res_fc06.exception_code == EXC_ILLEGAL_DATA_ADDRESS, (
            f"Expected exception 0x02 for FC06 @65535, got {res_fc06}"
        )
        res_fc16 = modbus_client.write_registers(
            address=65530, values=[1, 2, 3], device_id=unit_id
        )
        assert res_fc16.isError()
        assert res_fc16.exception_code == EXC_ILLEGAL_DATA_ADDRESS, (
            f"Expected exception 0x02 for FC16 @65530, got {res_fc16}"
        )
