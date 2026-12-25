"""Calibration & NVM Persistence Integration Tests.

Tests the KEY1/KEY2 unlock sequence (positive and negative cases), SNTP IP
EEPROM commit via sntp_commit coil, and EEPROM wear-leveling cleanup stress.
"""

import pytest
from register_map import (
    pack_float32_to_registers,
    pack_uint32_to_registers,
    unpack_registers_to_float32,
    unpack_registers_to_uint32,
)
from test_config import (
    COIL_SNTP_COMMIT,
    HR_KEY1,
    HR_KEY2,
    HR_LAST_OPERATION_INFO,
    HR_LAST_OPERATION_INFO_SIZE,
    HR_SNTP_SERVER_IP,
    HR_SNTP_SERVER_IP_SIZE,
    IR_ADC_0_CALIBRATED,
    REG_MAP,
)

KEY1_UNLOCK = 0x5555
KEY2_UNLOCK = 0xDDDD
SENTINEL_STATUS = 0xFFFFFFFF
FLOAT_TOL = 1e-6

# EEPROM-emulation status codes stored in last_operation_info
# (application/bsp/stm/stm32h563/Middlewares/ST/EEPROM_Emul/Core/
#  eeprom_emul_types.h): EE_OK = 0U on success, EE_CLEANUP_REQUIRED = 0x100U
# when the write succeeded but a flash page cleanup is due.
EE_OK = 0x0
EE_CLEANUP_REQUIRED = 0x100


@pytest.mark.hardware
@pytest.mark.calibration
class TestCalibrationSequence:
    """Tests for ADC calibration unlock/commit and SNTP NVM commit."""

    @staticmethod
    def _reset_api_status(modbus_client, unit_id) -> None:
        status = modbus_client.write_registers(
            HR_LAST_OPERATION_INFO,
            pack_uint32_to_registers(SENTINEL_STATUS),
            device_id=unit_id,
        )
        assert not status.isError(), f"Failed to reset apiStatus: {status}"

    @staticmethod
    def _get_api_status(modbus_client, unit_id) -> int:
        status = modbus_client.read_holding_registers(
            HR_LAST_OPERATION_INFO,
            count=HR_LAST_OPERATION_INFO_SIZE,
            device_id=unit_id,
        )
        assert not status.isError(), f"Failed to read apiStatus: {status}"
        return unpack_registers_to_uint32(status.registers)

    @staticmethod
    def _write_adc0_calibration(
        modbus_client,
        unit_id,
        scale: float = 10.0,
        offset: float = 0.0,
        dead_zone: float = 0.0,
    ) -> None:
        scale_addr = REG_MAP.hr("adc_0_scale_factor")
        offset_addr = REG_MAP.hr("adc_0_offset_term")
        dead_addr = REG_MAP.hr("adc_0_dead_zone")

        for addr, val, label in (
            (scale_addr, scale, "scale_factor"),
            (offset_addr, offset, "offset_term"),
            (dead_addr, dead_zone, "dead_zone"),
        ):
            w_res = modbus_client.write_registers(
                addr, pack_float32_to_registers(val), device_id=unit_id
            )
            assert not w_res.isError(), f"Failed to write {label}: {w_res}"
            r_res = modbus_client.read_holding_registers(
                addr, count=2, device_id=unit_id
            )
            assert not r_res.isError(), f"Failed to read {label}: {r_res}"
            got = unpack_registers_to_float32(r_res.registers)
            assert abs(got - val) < FLOAT_TOL, (
                f"{label} mismatch: expected {val}, got {got}"
            )

    def test_calibration_sequence(self, modbus_client, unit_id):
        """Valid KEY1/KEY2 sequence commits calibration to EEPROM (EE_OK)."""
        scale_addr = REG_MAP.hr("adc_0_scale_factor")
        orig = modbus_client.read_holding_registers(
            scale_addr, count=6, device_id=unit_id
        )
        assert not orig.isError()
        orig_regs = list(orig.registers)
        orig_scale = unpack_registers_to_float32(orig_regs[0:2])

        try:
            r_before = modbus_client.read_input_registers(
                IR_ADC_0_CALIBRATED, count=2, device_id=unit_id
            )
            assert not r_before.isError()
            r_before_val = unpack_registers_to_float32(r_before.registers)

            self._write_adc0_calibration(modbus_client, unit_id)

            self._reset_api_status(modbus_client, unit_id)
            assert self._get_api_status(modbus_client, unit_id) == (SENTINEL_STATUS)

            assert not modbus_client.write_register(
                HR_KEY1, KEY1_UNLOCK, device_id=unit_id
            ).isError()
            assert not modbus_client.write_register(
                HR_KEY2, KEY2_UNLOCK, device_id=unit_id
            ).isError()

            op_status = self._get_api_status(modbus_client, unit_id)
            # Successful EEPROM save reports EE_OK == 0 (eeprom_emul_types.h).
            assert op_status == EE_OK, (
                f"Expected EE_OK (0) after unlock, got {op_status:#x}"
            )

            r_after = modbus_client.read_input_registers(
                IR_ADC_0_CALIBRATED, count=2, device_id=unit_id
            )
            assert not r_after.isError()
            r_after_val = unpack_registers_to_float32(r_after.registers)
            # The test writes scale 10.0 (default of _write_adc0_calibration);
            # if the previous scale differed (e.g. the default 1.0), the
            # calibrated value must actually change.
            if abs(orig_scale - 10.0) > FLOAT_TOL:
                assert abs(r_after_val - r_before_val) > FLOAT_TOL, (
                    f"Calibrated value did not change: before={r_before_val} "
                    f"after={r_after_val} (orig_scale={orig_scale})"
                )
        finally:
            restore_cal = modbus_client.write_registers(
                scale_addr, orig_regs, device_id=unit_id
            )
            restore_k1 = modbus_client.write_register(
                HR_KEY1, KEY1_UNLOCK, device_id=unit_id
            )
            restore_k2 = modbus_client.write_register(
                HR_KEY2, KEY2_UNLOCK, device_id=unit_id
            )
            for res in (restore_cal, restore_k1, restore_k2):
                assert not res.isError(), f"Restore write failed: {res}"

    @pytest.mark.parametrize(
        "seq",
        [
            [(HR_KEY1, 0x1234), (HR_KEY2, KEY2_UNLOCK)],
            [(HR_KEY1, KEY1_UNLOCK), (HR_KEY2, 0x1234)],
            [(HR_KEY2, KEY2_UNLOCK)],
            [(HR_KEY2, KEY2_UNLOCK), (HR_KEY1, KEY1_UNLOCK)],
        ],
        ids=[
            "wrong_key1",
            "wrong_key2",
            "key2_only",
            "reversed_order",
        ],
    )
    def test_calibration_negative_unlock_does_not_write_eeprom(
        self, modbus_client, unit_id, seq
    ):
        """Invalid unlock sequences must not trigger EEPROM writes."""
        self._reset_api_status(modbus_client, unit_id)
        assert self._get_api_status(modbus_client, unit_id) == SENTINEL_STATUS

        for addr, val in seq:
            res = modbus_client.write_register(addr, val, device_id=unit_id)
            assert not res.isError()

        assert self._get_api_status(modbus_client, unit_id) == SENTINEL_STATUS

    def test_sntp_commit_writes_eeprom(self, modbus_client, unit_id):
        """Writing True to sntp_commit (coil 31) persists SNTP IP to EEPROM."""
        orig = modbus_client.read_holding_registers(
            HR_SNTP_SERVER_IP, count=HR_SNTP_SERVER_IP_SIZE, device_id=unit_id
        )
        assert not orig.isError()
        orig_regs = list(orig.registers)

        try:
            self._reset_api_status(modbus_client, unit_id)
            assert self._get_api_status(modbus_client, unit_id) == (SENTINEL_STATUS)
            res = modbus_client.write_coil(
                COIL_SNTP_COMMIT, value=True, device_id=unit_id
            )
            assert not res.isError()
            op_status = self._get_api_status(modbus_client, unit_id)
            # Narrow carve-out: the SNTP commit performs an EEPROM write that
            # may legitimately return EE_CLEANUP_REQUIRED (0x100) when a flash
            # page cleanup is due; the success case is EE_OK == 0.
            assert op_status in (EE_OK, EE_CLEANUP_REQUIRED), (
                f"Unexpected EEPROM status {op_status:#x} after sntp_commit"
            )
        finally:
            restore_ip = modbus_client.write_registers(
                HR_SNTP_SERVER_IP, orig_regs, device_id=unit_id
            )
            restore_commit = modbus_client.write_coil(
                COIL_SNTP_COMMIT, value=True, device_id=unit_id
            )
            assert not restore_ip.isError(), f"SNTP IP restore: {restore_ip}"
            assert not restore_commit.isError(), (
                f"SNTP commit restore: {restore_commit}"
            )

    @pytest.mark.slow
    def test_eeprom_cleanup(self, modbus_client, unit_id):
        """Repeated calibration saves exercise EEPROM page cleanup cleanly.

        50 iterations are enough to trigger a page cleanup; the written
        calibration values are re-read afterwards to prove persistence.
        """
        self._write_adc0_calibration(modbus_client, unit_id)
        scale_addr = REG_MAP.hr("adc_0_scale_factor")
        written = modbus_client.read_holding_registers(
            scale_addr, count=6, device_id=unit_id
        )
        assert not written.isError()
        written_regs = list(written.registers)

        expect_ok_next = False
        for itr in range(50):
            self._reset_api_status(modbus_client, unit_id)
            assert self._get_api_status(modbus_client, unit_id) == (SENTINEL_STATUS)

            assert not modbus_client.write_register(
                HR_KEY1, KEY1_UNLOCK, device_id=unit_id
            ).isError()
            assert not modbus_client.write_register(
                HR_KEY2, KEY2_UNLOCK, device_id=unit_id
            ).isError()

            last_op = self._get_api_status(modbus_client, unit_id)
            if expect_ok_next:
                # A cleanup-required status (0x100) is followed by EE_OK.
                assert last_op == EE_OK, (
                    f"Expected EE_OK (0) after cleanup-required, got "
                    f"{last_op:#x} at iteration {itr}"
                )
                expect_ok_next = False
            else:
                # EE_OK == 0 normally; EE_CLEANUP_REQUIRED (0x100) is allowed
                # when a flash page cleanup is due.
                assert last_op in (EE_OK, EE_CLEANUP_REQUIRED), (
                    f"EEPROM emulation write error {last_op:#x} at iteration {itr}"
                )
                if last_op == EE_CLEANUP_REQUIRED:
                    expect_ok_next = True

        # Persistence check: the calibration HRs still hold what was written.
        after = modbus_client.read_holding_registers(
            scale_addr, count=6, device_id=unit_id
        )
        assert not after.isError()
        assert list(after.registers) == written_regs, (
            f"Calibration changed after cleanup stress: {after.registers} "
            f"!= {written_regs}"
        )
