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

        try:
            r_before = modbus_client.read_input_registers(
                IR_ADC_0_CALIBRATED, count=2, device_id=unit_id
            )
            assert not r_before.isError()
            unpack_registers_to_float32(r_before.registers)

            self._write_adc0_calibration(modbus_client, unit_id)

            self._reset_api_status(modbus_client, unit_id)
            assert self._get_api_status(modbus_client, unit_id) == (
                SENTINEL_STATUS
            )

            assert not modbus_client.write_register(
                HR_KEY1, KEY1_UNLOCK, device_id=unit_id
            ).isError()
            assert not modbus_client.write_register(
                HR_KEY2, KEY2_UNLOCK, device_id=unit_id
            ).isError()

            op_status = self._get_api_status(modbus_client, unit_id)
            assert op_status in (0, 0x100)

            r_after = modbus_client.read_input_registers(
                IR_ADC_0_CALIBRATED, count=2, device_id=unit_id
            )
            assert not r_after.isError()
            unpack_registers_to_float32(r_after.registers)
        finally:
            modbus_client.write_registers(
                scale_addr, orig_regs, device_id=unit_id
            )
            modbus_client.write_register(
                HR_KEY1, KEY1_UNLOCK, device_id=unit_id
            )
            modbus_client.write_register(
                HR_KEY2, KEY2_UNLOCK, device_id=unit_id
            )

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
            assert self._get_api_status(modbus_client, unit_id) == (
                SENTINEL_STATUS
            )
            res = modbus_client.write_coil(
                COIL_SNTP_COMMIT, value=True, device_id=unit_id
            )
            assert not res.isError()
            op_status = self._get_api_status(modbus_client, unit_id)
            assert op_status in (0, 0x100)
        finally:
            modbus_client.write_registers(
                HR_SNTP_SERVER_IP, orig_regs, device_id=unit_id
            )
            modbus_client.write_coil(
                COIL_SNTP_COMMIT, value=True, device_id=unit_id
            )

    @pytest.mark.slow
    def test_eeprom_cleanup(self, modbus_client, unit_id):
        """Repeated calibration saves exercise EEPROM page cleanup cleanly."""
        self._write_adc0_calibration(modbus_client, unit_id)

        for itr in range(2000):
            self._reset_api_status(modbus_client, unit_id)
            assert self._get_api_status(modbus_client, unit_id) == (
                SENTINEL_STATUS
            )

            modbus_client.write_register(
                HR_KEY1, KEY1_UNLOCK, device_id=unit_id
            )
            modbus_client.write_register(
                HR_KEY2, KEY2_UNLOCK, device_id=unit_id
            )

            last_op = self._get_api_status(modbus_client, unit_id)
            assert last_op in (0, 0x100), (
                f"EEPROM emulation write error {last_op} at iteration {itr}"
            )
