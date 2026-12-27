"""Modbus Integration Test Configuration.

Sourced from config/jerry_registers.json via RegisterMap so all addresses stay
in sync with the firmware automatically.
"""

import os

from register_map import RegisterMap

# Target device connection defaults (overridable by CLI options or env vars)
MODBUS_HOST = os.environ.get("MODBUS_HOST", "192.168.1.100")
MODBUS_PORT = int(os.environ.get("MODBUS_PORT", "502"))
MODBUS_UNIT_ID = int(os.environ.get("MODBUS_UNIT_ID", "1"))

TIMEOUT = float(os.environ.get("MODBUS_TIMEOUT", "3.0"))
RECONNECT_DELAY = 1.0

REG_MAP = RegisterMap()

# Coils (FC01 / FC05 / FC15) — counts derived from the register map so they
# stay in sync with config/jerry_registers.json automatically.
COIL_DO_START = REG_MAP.coil("digital_output_0")
COIL_DO_COUNT = len(
    [
        c
        for c in REG_MAP.all_coils()
        if c.get("group") == "digital_outputs"
        and c["name"].startswith("digital_output")
    ]
)
COIL_DI_START = REG_MAP.coil("digital_input_0")
COIL_DI_COUNT = len(
    [c for c in REG_MAP.all_coils() if c.get("group") == "digital_inputs"]
)
COIL_PWM_EN_START = REG_MAP.coil("pwm_0_enable")
COIL_PWM_EN_COUNT = len(
    [c for c in REG_MAP.all_coils() if c.get("group") == "pwm_control"]
)
COIL_RTC_COMMIT = REG_MAP.coil("rtc_commit")
COIL_SNTP_COMMIT = REG_MAP.coil("sntp_commit")
COIL_EXT_CIRCUIT_EN = REG_MAP.coil("ext_circuit_en")
COIL_MIN_ADDR = REG_MAP.coil_min_addr()
COIL_MAX_ADDR = REG_MAP.coil_max_addr()

# Discrete Inputs (FC02)
DI_START = REG_MAP.di("digital_input_0")
DI_COUNT = len(REG_MAP.all_discrete_inputs())
DI_MIN_ADDR = REG_MAP.di_min_addr()
DI_MAX_ADDR = REG_MAP.di_max_addr()

# Holding Registers (FC03 / FC06 / FC16)
HR_PWM_0_AMPLITUDE = REG_MAP.hr("pwm_0_amplitude")
HR_PWM_0_PHASE = REG_MAP.hr("pwm_0_phase")
HR_PWM_1_AMPLITUDE = REG_MAP.hr("pwm_1_amplitude")
HR_PWM_1_PHASE = REG_MAP.hr("pwm_1_phase")
HR_PWM_2_AMPLITUDE = REG_MAP.hr("pwm_2_amplitude")
HR_PWM_2_PHASE = REG_MAP.hr("pwm_2_phase")
HR_PWM_3_AMPLITUDE = REG_MAP.hr("pwm_3_amplitude")
HR_PWM_3_PHASE = REG_MAP.hr("pwm_3_phase")

HR_ADC_0_VALUE = REG_MAP.hr("adc_0_value")
HR_ADC_1_VALUE = REG_MAP.hr("adc_1_value")
HR_ADC_2_VALUE = REG_MAP.hr("adc_2_value")
HR_ADC_3_VALUE = REG_MAP.hr("adc_3_value")

HR_KEY1 = REG_MAP.hr("key1")
HR_KEY2 = REG_MAP.hr("key2")
HR_SYSTEM_TICK_LOW = REG_MAP.hr("system_tick_low")
HR_SYSTEM_TICK_HIGH = REG_MAP.hr("system_tick_high")

HR_RTC_YEAR = REG_MAP.hr("rtc_year")
HR_RTC_MONTH = REG_MAP.hr("rtc_month")
HR_RTC_DAY = REG_MAP.hr("rtc_day")
HR_RTC_HOUR = REG_MAP.hr("rtc_hour")
HR_RTC_MINUTE = REG_MAP.hr("rtc_minute")
HR_RTC_SECOND = REG_MAP.hr("rtc_second")

HR_APP_VERSION_MAJOR = REG_MAP.hr("app_version_major")
HR_APP_VERSION_MINOR = REG_MAP.hr("app_version_minor")
HR_APP_VERSION_PATCH = REG_MAP.hr("app_version_patch")
HR_APP_BUILD_NUMBER = REG_MAP.hr("app_build_number")
HR_APP_BUILD_NUMBER_SIZE = REG_MAP.hr_size("app_build_number")
HR_SNTP_SERVER_IP = REG_MAP.hr("sntp_server_ip")
HR_SNTP_SERVER_IP_SIZE = REG_MAP.hr_size("sntp_server_ip")
HR_LAST_OPERATION_INFO = REG_MAP.hr("last_operation_info")
HR_LAST_OPERATION_INFO_SIZE = REG_MAP.hr_size("last_operation_info")

HR_MIN_ADDR = REG_MAP.hr_min_addr()
HR_MAX_ADDR = REG_MAP.hr_max_addr()

# Input Registers (FC04)
IR_ADC_0_VALUE = REG_MAP.ir("adc_0_value")
IR_ADC_1_VALUE = REG_MAP.ir("adc_1_value")
IR_ADC_2_VALUE = REG_MAP.ir("adc_2_value")
IR_ADC_3_VALUE = REG_MAP.ir("adc_3_value")
IR_ADC_0_CALIBRATED = REG_MAP.ir("adc_0_calibrated_value")
IR_ADC_1_CALIBRATED = REG_MAP.ir("adc_1_calibrated_value")
IR_ADC_2_CALIBRATED = REG_MAP.ir("adc_2_calibrated_value")
IR_ADC_3_CALIBRATED = REG_MAP.ir("adc_3_calibrated_value")
IR_APP_VERSION_MAJOR = REG_MAP.ir("app_version_major")
IR_APP_VERSION_MINOR = REG_MAP.ir("app_version_minor")
IR_APP_VERSION_PATCH = REG_MAP.ir("app_version_patch")
IR_APP_BUILD_NUMBER = REG_MAP.ir("app_build_number")
IR_APP_BUILD_NUMBER_SIZE = REG_MAP.ir_size("app_build_number")
IR_MIN_ADDR = REG_MAP.ir_min_addr()
IR_MAX_ADDR = REG_MAP.ir_max_addr()

# Modbus protocol limits
MAX_COILS_READ = 2000
MAX_COILS_WRITE = 1968
MAX_REGISTERS_READ = 125
MAX_REGISTERS_WRITE = 123
