/**
 * @file modbus_device_callbacks.c
 * @brief Modbus callback implementations for jerry_device backed by Data Pool.
 *
 * IMPORTANT: This file is maintained by the user and will NOT be overwritten
 * by the code generator. All runtime register values are owned by the Central
 * Data Pool (no duplicate Modbus register RAM).
 *
 * @copyright Copyright (c) 2026
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "app_data_pool.h"
#include "app_version.h"
#include "bsp.h"
#include "data_pool.h"
#include "digital_output.h"
#include "jerry_device_registers.h"
#include "modbus_callbacks.h"
#include "rtc_manager.h"
#include "tx_api.h"

/* ==========================================================================
 * Helper Macros & Lookup Tables
 * ========================================================================== */

#define ADDR_IN_RANGE_FROM_ZERO(addr, max) ((addr) <= (max))
#define ADDR_IN_RANGE_NONZERO(addr, min, max) \
    (((addr) >= (min)) && ((addr) <= (max)))
#define KEY1_UNLOCK_VALUE (0x5555U)
#define KEY2_UNLOCK_VALUE (0xDDDDU)

typedef struct
{
    uint16_t        base_addr;
    DataPool_IdType dp_id;
    bool            is_float;
} modbus_reg32_map_t;

typedef struct
{
    uint16_t        addr;
    DataPool_IdType dp_id;
} modbus_reg16_map_t;

static const DataPool_IdType kDoIds[16] = {
    DATA_POOL_ID_DIGITALOUTPUT0,  DATA_POOL_ID_DIGITALOUTPUT1,
    DATA_POOL_ID_DIGITALOUTPUT2,  DATA_POOL_ID_DIGITALOUTPUT3,
    DATA_POOL_ID_DIGITALOUTPUT4,  DATA_POOL_ID_DIGITALOUTPUT5,
    DATA_POOL_ID_DIGITALOUTPUT6,  DATA_POOL_ID_DIGITALOUTPUT7,
    DATA_POOL_ID_DIGITALOUTPUT8,  DATA_POOL_ID_DIGITALOUTPUT9,
    DATA_POOL_ID_DIGITALOUTPUT10, DATA_POOL_ID_DIGITALOUTPUT11,
    DATA_POOL_ID_DIGITALOUTPUT12, DATA_POOL_ID_DIGITALOUTPUT13,
    DATA_POOL_ID_DIGITALOUTPUT14, DATA_POOL_ID_DIGITALOUTPUT15,
};

static const DataPool_IdType kDiIds[8] = {
    DATA_POOL_ID_DIGITALINPUT0, DATA_POOL_ID_DIGITALINPUT1,
    DATA_POOL_ID_DIGITALINPUT2, DATA_POOL_ID_DIGITALINPUT3,
    DATA_POOL_ID_DIGITALINPUT4, DATA_POOL_ID_DIGITALINPUT5,
    DATA_POOL_ID_DIGITALINPUT6, DATA_POOL_ID_DIGITALINPUT7,
};

static const DataPool_IdType kPwmEnIds[4] = {
    DATA_POOL_ID_PWM0ENABLE,
    DATA_POOL_ID_PWM1ENABLE,
    DATA_POOL_ID_PWM2ENABLE,
    DATA_POOL_ID_PWM3ENABLE,
};

static const modbus_reg32_map_t kHr32Map[] = {
    {JERRY_DEVICE_HR_ADC_0_SCALE_FACTOR, DATA_POOL_ID_ADC0SCALINGFACTOR, true},
    {JERRY_DEVICE_HR_ADC_0_OFFSET_TERM, DATA_POOL_ID_ADC0OFFSETTERM, true},
    {JERRY_DEVICE_HR_ADC_0_DEAD_ZONE, DATA_POOL_ID_ADC0DEADZONE, true},
    {JERRY_DEVICE_HR_ADC_1_SCALE_FACTOR, DATA_POOL_ID_ADC1SCALINGFACTOR, true},
    {JERRY_DEVICE_HR_ADC_1_OFFSET_TERM, DATA_POOL_ID_ADC1OFFSETTERM, true},
    {JERRY_DEVICE_HR_ADC_1_DEAD_ZONE, DATA_POOL_ID_ADC1DEADZONE, true},
    {JERRY_DEVICE_HR_ADC_2_SCALE_FACTOR, DATA_POOL_ID_ADC2SCALINGFACTOR, true},
    {JERRY_DEVICE_HR_ADC_2_OFFSET_TERM, DATA_POOL_ID_ADC2OFFSETTERM, true},
    {JERRY_DEVICE_HR_ADC_2_DEAD_ZONE, DATA_POOL_ID_ADC2DEADZONE, true},
    {JERRY_DEVICE_HR_ADC_3_SCALE_FACTOR, DATA_POOL_ID_ADC3SCALINGFACTOR, true},
    {JERRY_DEVICE_HR_ADC_3_OFFSET_TERM, DATA_POOL_ID_ADC3OFFSETTERM, true},
    {JERRY_DEVICE_HR_ADC_3_DEAD_ZONE, DATA_POOL_ID_ADC3DEADZONE, true},
    {JERRY_DEVICE_HR_SNTP_SERVER_IP, DATA_POOL_ID_SNTPSERVERIP, false},
    {JERRY_DEVICE_HR_LAST_OPERATION_INFO, DATA_POOL_ID_LASTOPERATIONINFO,
     false},
};

static const modbus_reg16_map_t kHr16ReadMap[] = {
    {JERRY_DEVICE_HR_PWM_0_AMPLITUDE, DATA_POOL_ID_PWM0AMPLITUDE},
    {JERRY_DEVICE_HR_PWM_0_PHASE, DATA_POOL_ID_PWM0PHASE},
    {JERRY_DEVICE_HR_PWM_1_AMPLITUDE, DATA_POOL_ID_PWM1AMPLITUDE},
    {JERRY_DEVICE_HR_PWM_1_PHASE, DATA_POOL_ID_PWM1PHASE},
    {JERRY_DEVICE_HR_PWM_2_AMPLITUDE, DATA_POOL_ID_PWM2AMPLITUDE},
    {JERRY_DEVICE_HR_PWM_2_PHASE, DATA_POOL_ID_PWM2PHASE},
    {JERRY_DEVICE_HR_PWM_3_AMPLITUDE, DATA_POOL_ID_PWM3AMPLITUDE},
    {JERRY_DEVICE_HR_PWM_3_PHASE, DATA_POOL_ID_PWM3PHASE},
    {JERRY_DEVICE_HR_ADC_0_VALUE, DATA_POOL_ID_ADC0RAW},
    {JERRY_DEVICE_HR_ADC_1_VALUE, DATA_POOL_ID_ADC1RAW},
    {JERRY_DEVICE_HR_ADC_2_VALUE, DATA_POOL_ID_ADC2RAW},
    {JERRY_DEVICE_HR_ADC_3_VALUE, DATA_POOL_ID_ADC3RAW},
    {JERRY_DEVICE_HR_SYSTEM_TICK_LOW, DATA_POOL_ID_SYSTEMTICKLOW},
    {JERRY_DEVICE_HR_SYSTEM_TICK_HIGH, DATA_POOL_ID_SYSTEMTICKHIGH},
    {JERRY_DEVICE_HR_RTC_YEAR, DATA_POOL_ID_RTCYEAR},
    {JERRY_DEVICE_HR_RTC_MONTH, DATA_POOL_ID_RTCMONTH},
    {JERRY_DEVICE_HR_RTC_DAY, DATA_POOL_ID_RTCDAY},
    {JERRY_DEVICE_HR_RTC_HOUR, DATA_POOL_ID_RTCHOUR},
    {JERRY_DEVICE_HR_RTC_MINUTE, DATA_POOL_ID_RTCMINUTE},
    {JERRY_DEVICE_HR_RTC_SECOND, DATA_POOL_ID_RTCSECOND},
};

/* ==========================================================================
 * Private Helpers
 * ========================================================================== */

static modbus_exception_t dp_status_to_modbus_exception(DataPool_StatusType st)
{
    modbus_exception_t ex;

    switch (st)
    {
        case DATA_POOL_OK:
        case DATA_POOL_OK_CORRECTED:
            ex = MODBUS_EXCEPTION_NONE;
            break;
        case DATA_POOL_ERR_CORRUPT:
            ex = MODBUS_EXCEPTION_MEMORY_PARITY_ERROR;
            break;
        case DATA_POOL_ERR_OUT_OF_RANGE:
            ex = MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE;
            break;
        default:
            ex = MODBUS_EXCEPTION_SLAVE_DEVICE_FAILURE;
            break;
    }

    return ex;
}

static const modbus_reg32_map_t *find_hr32_entry(uint16_t addr)
{
    const modbus_reg32_map_t *found = NULL;
    size_t                    count = sizeof(kHr32Map) / sizeof(kHr32Map[0]);

    for (size_t i = 0U; (i < count) && (found == NULL); i++)
    {
        uint16_t hi_addr = (uint16_t)(kHr32Map[i].base_addr + 1U);
        if ((addr == kHr32Map[i].base_addr) || (addr == hi_addr))
        {
            found = &kHr32Map[i];
        }
    }

    return found;
}

static const modbus_reg16_map_t *find_hr16_entry(uint16_t addr)
{
    const modbus_reg16_map_t *found = NULL;
    size_t count = sizeof(kHr16ReadMap) / sizeof(kHr16ReadMap[0]);

    for (size_t i = 0U; (i < count) && (found == NULL); i++)
    {
        if (addr == kHr16ReadMap[i].addr)
        {
            found = &kHr16ReadMap[i];
        }
    }

    return found;
}

static modbus_exception_t read_raw32_word(DataPool_CtxType *ctx,
                                          DataPool_IdType   dp_id,
                                          uint16_t          word_index,
                                          uint16_t         *register_slot)
{
    uint8_t             raw[4] = {0U, 0U, 0U, 0U};
    DataPool_StatusType st     = DataPool_Read(ctx, dp_id, raw, sizeof(raw));
    modbus_exception_t  ex     = dp_status_to_modbus_exception(st);

    if (ex == MODBUS_EXCEPTION_NONE)
    {
        uint16_t lo;
        uint16_t hi;
        if ((word_index & 1U) != 0U)
        {
            lo = (uint16_t)raw[2];
            hi = (uint16_t)raw[3];
        }
        else
        {
            lo = (uint16_t)raw[0];
            hi = (uint16_t)raw[1];
        }
        *register_slot = (uint16_t)((hi << 8U) | lo);
    }

    return ex;
}

static void u32_word_to_reg(uint32_t val, uint16_t word_index,
                            uint16_t *register_slot)
{
    if ((word_index & 1U) != 0U)
    {
        *register_slot = (uint16_t)(val & 0xFFFFU);
    }
    else
    {
        *register_slot = (uint16_t)(val >> 16U);
    }
}

static bool range_includes(uint16_t start, uint16_t end, uint16_t lo,
                           uint16_t hi)
{
    return (start <= hi) && (end >= lo);
}

static bool range_includes_pair(uint16_t start, uint16_t end, uint16_t base)
{
    uint16_t hi = (uint16_t)(base + 1U);
    return range_includes(start, end, base, hi);
}

static void sample_adc_to_pool(DataPool_CtxType *ctx, uint8_t channel,
                               DataPool_IdType dp_id)
{
    if (BSP_ADC1_IsFilterSettled())
    {
        float32_t adc_val = 0.0F;
        uint16_t  raw;

        if (BSP_OK != BSP_ADC1_GetFilteredValue(channel, &adc_val))
        {
            adc_val = 0.0F;
        }
        raw = (uint16_t)adc_val;
        (void)DataPool_Write(ctx, dp_id, &raw, sizeof(raw));
    }
}

static modbus_exception_t sample_calibrated_to_pool(
    DataPool_CtxType *ctx, uint8_t channel, DataPool_IdType scale_id,
    DataPool_IdType offset_id, DataPool_IdType dead_zone_id,
    DataPool_IdType out_id)
{
    float               scale_factor = 1.0F;
    float               offset_term  = 0.0F;
    float               dead_zone    = 0.0F;
    DataPool_StatusType st;
    modbus_exception_t  ex;

    st = DataPool_Read(ctx, scale_id, &scale_factor, sizeof(scale_factor));
    ex = dp_status_to_modbus_exception(st);

    if (ex == MODBUS_EXCEPTION_NONE)
    {
        st = DataPool_Read(ctx, offset_id, &offset_term, sizeof(offset_term));
        ex = dp_status_to_modbus_exception(st);
    }

    if (ex == MODBUS_EXCEPTION_NONE)
    {
        st = DataPool_Read(ctx, dead_zone_id, &dead_zone, sizeof(dead_zone));
        ex = dp_status_to_modbus_exception(st);
    }

    if ((ex == MODBUS_EXCEPTION_NONE) && BSP_ADC1_IsFilterSettled())
    {
        float32_t raw_volts = 0.0F;
        float     calibrated;

        if (BSP_OK != BSP_ADC1_GetFilteredValue(channel, &raw_volts))
        {
            raw_volts = 0.0F;
        }

        calibrated = (scale_factor * raw_volts) + offset_term;
        if ((calibrated > -dead_zone) && (calibrated < dead_zone))
        {
            calibrated = 0.0F;
        }

        (void)DataPool_Write(ctx, out_id, &calibrated, sizeof(calibrated));
    }

    return ex;
}

static void update_system_tick_in_pool(DataPool_CtxType *ctx)
{
    ULONG    ticks = tx_time_get();
    uint16_t low   = (uint16_t)(ticks & 0xFFFFUL);
    uint16_t high  = (uint16_t)((ticks >> 16U) & 0xFFFFUL);

    (void)DataPool_Set_SystemTickLow(ctx, low);
    (void)DataPool_Set_SystemTickHigh(ctx, high);
}

static bsp_error_t read_di_and_store(DataPool_CtxType *ctx, uint32_t channel,
                                     DataPool_IdType dp_id, bool *out_val)
{
    uint32_t    in_val = 0U;
    bsp_error_t status = BSP_GPIODI_Read(channel, &in_val);

    if (BSP_OK == status)
    {
        bool val = (in_val != 0U);
        (void)DataPool_Write(ctx, dp_id, &val, sizeof(val));
        *out_val = val;
    }

    return status;
}

static modbus_exception_t read_u16_item(DataPool_CtxType *ctx,
                                        DataPool_IdType   dp_id,
                                        uint16_t         *out_reg)
{
    uint16_t            val = 0U;
    DataPool_StatusType st  = DataPool_Read(ctx, dp_id, &val, sizeof(val));
    modbus_exception_t  ex  = dp_status_to_modbus_exception(st);

    if (ex == MODBUS_EXCEPTION_NONE)
    {
        *out_reg = val;
    }

    return ex;
}

static modbus_exception_t write_u16_item(DataPool_CtxType *ctx,
                                         DataPool_IdType dp_id, uint16_t val)
{
    DataPool_StatusType st = DataPool_Write(ctx, dp_id, &val, sizeof(val));
    return dp_status_to_modbus_exception(st);
}

static modbus_exception_t update_pwm_channel(DataPool_CtxType *ctx,
                                             uint8_t           channel_idx,
                                             bool is_amplitude, uint16_t value)
{
    static const DataPool_IdType kAmpIds[4] = {
        DATA_POOL_ID_PWM0AMPLITUDE, DATA_POOL_ID_PWM1AMPLITUDE,
        DATA_POOL_ID_PWM2AMPLITUDE, DATA_POOL_ID_PWM3AMPLITUDE};
    static const DataPool_IdType kPhaseIds[4] = {
        DATA_POOL_ID_PWM0PHASE, DATA_POOL_ID_PWM1PHASE, DATA_POOL_ID_PWM2PHASE,
        DATA_POOL_ID_PWM3PHASE};

    uint16_t           amp   = 0U;
    uint16_t           phase = 0U;
    modbus_exception_t ex    = MODBUS_EXCEPTION_NONE;

    if (is_amplitude)
    {
        if (value > 10000U)
        {
            ex = MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE;
        }
        else
        {
            ex = write_u16_item(ctx, kAmpIds[channel_idx], value);
            if (ex == MODBUS_EXCEPTION_NONE)
            {
                amp = value;
                ex  = read_u16_item(ctx, kPhaseIds[channel_idx], &phase);
            }
        }
    }
    else
    {
        if ((value > 360U) && (value != 0xFFFFU))
        {
            ex = MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE;
        }
        else
        {
            ex = write_u16_item(ctx, kPhaseIds[channel_idx], value);
            if (ex == MODBUS_EXCEPTION_NONE)
            {
                phase = value;
                ex    = read_u16_item(ctx, kAmpIds[channel_idx], &amp);
            }
        }
    }

    if (ex == MODBUS_EXCEPTION_NONE)
    {
        uint8_t hw_ch = (uint8_t)(channel_idx + 1U);
        float   norm  = ((float)amp) / 10000.0F;
        (void)BSP_SinePwm_Update(hw_ch, norm, phase);
    }

    return ex;
}

static modbus_exception_t write_hr32_words(DataPool_CtxType         *ctx,
                                           const modbus_reg32_map_t *entry32,
                                           const uint16_t            words[2])
{
    DataPool_StatusType st;

    if (entry32->is_float)
    {
        uint8_t raw[4];

        raw[0] = (uint8_t)(words[0] & 0xFFU);
        raw[1] = (uint8_t)(words[0] >> 8U);
        raw[2] = (uint8_t)(words[1] & 0xFFU);
        raw[3] = (uint8_t)(words[1] >> 8U);
        st     = DataPool_Write(ctx, entry32->dp_id, raw, sizeof(raw));
    }
    else
    {
        uint32_t hi   = (uint32_t)words[0];
        uint32_t lo   = (uint32_t)words[1];
        uint32_t uval = (hi << 16U) | lo;
        st = DataPool_Write(ctx, entry32->dp_id, &uval, sizeof(uval));
    }

    return dp_status_to_modbus_exception(st);
}

static DataPool_StatusType save_adc_calibration(DataPool_CtxType *ctx)
{
    static const DataPool_IdType kAdcCalIds[12] = {
        DATA_POOL_ID_ADC0SCALINGFACTOR, DATA_POOL_ID_ADC0OFFSETTERM,
        DATA_POOL_ID_ADC0DEADZONE,      DATA_POOL_ID_ADC1SCALINGFACTOR,
        DATA_POOL_ID_ADC1OFFSETTERM,    DATA_POOL_ID_ADC1DEADZONE,
        DATA_POOL_ID_ADC2SCALINGFACTOR, DATA_POOL_ID_ADC2OFFSETTERM,
        DATA_POOL_ID_ADC2DEADZONE,      DATA_POOL_ID_ADC3SCALINGFACTOR,
        DATA_POOL_ID_ADC3OFFSETTERM,    DATA_POOL_ID_ADC3DEADZONE,
    };

    DataPool_StatusType st    = DATA_POOL_OK;
    size_t              count = sizeof(kAdcCalIds) / sizeof(kAdcCalIds[0]);

    for (size_t i = 0U; (i < count) && ((st == DATA_POOL_OK) ||
                                        (st == DATA_POOL_OK_CORRECTED));
         i++)
    {
        st = DataPool_Save(ctx, kAdcCalIds[i]);
    }

    return st;
}

static modbus_exception_t read_single_coil_value(DataPool_CtxType *ctx,
                                                 uint16_t addr, bool *out_val)
{
    modbus_exception_t ex = MODBUS_EXCEPTION_NONE;

    if (ADDR_IN_RANGE_FROM_ZERO(addr, JERRY_DEVICE_COIL_DIGITAL_OUTPUT_15))
    {
        uint16_t offset = (uint16_t)(addr - JERRY_DEVICE_COIL_DIGITAL_OUTPUT_0);
        uint8_t  ch     = (uint8_t)offset;
        if (BSP_OK != DigitalOutput_GetChannel(ch, out_val))
        {
            ex = MODBUS_EXCEPTION_SLAVE_DEVICE_FAILURE;
        }
        else
        {
            (void)DataPool_Write(ctx, kDoIds[offset], out_val,
                                 sizeof(*out_val));
        }
    }
    else if (ADDR_IN_RANGE_NONZERO(addr, JERRY_DEVICE_COIL_DIGITAL_INPUT_0,
                                   JERRY_DEVICE_COIL_DIGITAL_INPUT_7))
    {
        uint16_t offset = (uint16_t)(addr - JERRY_DEVICE_COIL_DIGITAL_INPUT_0);
        uint32_t ch     = (uint32_t)offset;
        if (BSP_OK != read_di_and_store(ctx, ch, kDiIds[offset], out_val))
        {
            ex = MODBUS_EXCEPTION_SLAVE_DEVICE_FAILURE;
        }
    }
    else if (ADDR_IN_RANGE_NONZERO(addr, JERRY_DEVICE_COIL_PWM_0_ENABLE,
                                   JERRY_DEVICE_COIL_PWM_3_ENABLE))
    {
        uint16_t offset = (uint16_t)(addr - JERRY_DEVICE_COIL_PWM_0_ENABLE);
        DataPool_StatusType st =
            DataPool_Read(ctx, kPwmEnIds[offset], out_val, sizeof(*out_val));
        ex = dp_status_to_modbus_exception(st);
    }
    else
    {
        DataPool_IdType dp_id = DATA_POOL_ID_MAX;
        switch (addr)
        {
            case JERRY_DEVICE_COIL_RTC_COMMIT:
                dp_id = DATA_POOL_ID_RTCCOMMIT;
                break;
            case JERRY_DEVICE_COIL_SNTP_COMMIT:
                dp_id = DATA_POOL_ID_SNTPCOMMIT;
                break;
            case JERRY_DEVICE_COIL_EXT_CIRCUIT_EN:
                dp_id = DATA_POOL_ID_EXTCIRCUITEN;
                break;
            default:
                ex = MODBUS_EXCEPTION_ILLEGAL_DATA_ADDRESS;
                break;
        }

        if (ex == MODBUS_EXCEPTION_NONE)
        {
            DataPool_StatusType st =
                DataPool_Read(ctx, dp_id, out_val, sizeof(*out_val));
            ex = dp_status_to_modbus_exception(st);
        }
    }

    return ex;
}

/* ==========================================================================
 * Coil Callbacks (FC01, FC05, FC15)
 * ========================================================================== */

modbus_exception_t modbus_cb_read_coils(uint16_t start_address,
                                        uint16_t quantity, uint8_t *coil_values)
{
    DataPool_CtxType  *ctx = AppDataPool_GetCtx();
    modbus_exception_t ex  = MODBUS_EXCEPTION_NONE;

    if (quantity == 0U)
    {
        ex = MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE;
    }
    else
    {
        uint16_t end_address = (uint16_t)((start_address + quantity) - 1U);

        if (!ADDR_IN_RANGE_FROM_ZERO(start_address,
                                     JERRY_DEVICE_COIL_MAX_ADDR) ||
            !ADDR_IN_RANGE_FROM_ZERO(end_address, JERRY_DEVICE_COIL_MAX_ADDR))
        {
            ex = MODBUS_EXCEPTION_ILLEGAL_DATA_ADDRESS;
        }
        else
        {
            uint16_t byte_count = (uint16_t)((quantity + 7U) / 8U);
            for (uint16_t i = 0U; i < byte_count; i++)
            {
                coil_values[i] = 0U;
            }

            for (uint16_t i = 0U;
                 (i < quantity) && (ex == MODBUS_EXCEPTION_NONE); i++)
            {
                uint16_t addr  = (uint16_t)(start_address + i);
                bool     value = false;

                ex = read_single_coil_value(ctx, addr, &value);
                if ((ex == MODBUS_EXCEPTION_NONE) && value)
                {
                    uint16_t byte_index = i / 8U;
                    uint16_t bit_index  = i % 8U;
                    coil_values[byte_index] |= (uint8_t)(1U << bit_index);
                }
            }
        }
    }

    return ex;
}

modbus_exception_t modbus_cb_write_single_coil(uint16_t address, bool value)
{
    DataPool_CtxType  *ctx = AppDataPool_GetCtx();
    modbus_exception_t ex  = MODBUS_EXCEPTION_NONE;

    if (ADDR_IN_RANGE_FROM_ZERO(address, JERRY_DEVICE_COIL_DIGITAL_OUTPUT_15))
    {
        uint16_t offset =
            (uint16_t)(address - JERRY_DEVICE_COIL_DIGITAL_OUTPUT_0);
        uint8_t     ch    = (uint8_t)offset;
        bsp_error_t doErr = DigitalOutput_SetChannel(ch, value);
        if (BSP_OK != doErr)
        {
            ex = MODBUS_EXCEPTION_SLAVE_DEVICE_FAILURE;
        }
        else
        {
            ex = dp_status_to_modbus_exception(
                DataPool_Write(ctx, kDoIds[offset], &value, sizeof(value)));
        }
    }
    else if (ADDR_IN_RANGE_NONZERO(address, JERRY_DEVICE_COIL_PWM_0_ENABLE,
                                   JERRY_DEVICE_COIL_PWM_3_ENABLE))
    {
        uint16_t offset = (uint16_t)(address - JERRY_DEVICE_COIL_PWM_0_ENABLE);
        ex              = dp_status_to_modbus_exception(
            DataPool_Write(ctx, kPwmEnIds[offset], &value, sizeof(value)));
    }
    else
    {
        switch (address)
        {
            case JERRY_DEVICE_COIL_RTC_COMMIT:
                (void)DataPool_Set_RtcCommit(ctx, value);
                if (value)
                {
                    uint16_t year   = 2026U;
                    uint16_t month  = 1U;
                    uint16_t day    = 1U;
                    uint16_t hour   = 0U;
                    uint16_t minute = 0U;
                    uint16_t second = 0U;

                    (void)DataPool_Get_RtcYear(ctx, &year);
                    (void)DataPool_Get_RtcMonth(ctx, &month);
                    (void)DataPool_Get_RtcDay(ctx, &day);
                    (void)DataPool_Get_RtcHour(ctx, &hour);
                    (void)DataPool_Get_RtcMinute(ctx, &minute);
                    (void)DataPool_Get_RtcSecond(ctx, &second);

                    App_RTC_TimeTypeDef timeDate = {
                        .hours   = (uint8_t)hour,
                        .minutes = (uint8_t)minute,
                        .seconds = (uint8_t)second,
                        .date    = (uint8_t)day,
                        .month   = (uint8_t)month,
                        .year    = ((year >= 2000U) ? (uint8_t)(year - 2000U)
                                                    : (uint8_t)0U),
                        .weekday = 1U};
                    (void)RTC_Manager_SetTimeAndDate(&timeDate);
                }
                break;

            case JERRY_DEVICE_COIL_SNTP_COMMIT:
                (void)DataPool_Set_SntpCommit(ctx, value);
                if (value)
                {
                    DataPool_StatusType st =
                        DataPool_Save(ctx, DATA_POOL_ID_SNTPSERVERIP);
                    ex = dp_status_to_modbus_exception(st);
                }
                break;

            case JERRY_DEVICE_COIL_EXT_CIRCUIT_EN:
                (void)DataPool_Set_ExtCircuitEn(ctx, value);
                if (value)
                {
                    BSP_ExternalCircuit_Enable();
                }
                else
                {
                    BSP_ExternalCircuit_Disable();
                }
                break;

            default:
                ex = MODBUS_EXCEPTION_ILLEGAL_DATA_ADDRESS;
                break;
        }
    }

    return ex;
}

modbus_exception_t modbus_cb_write_multiple_coils(uint16_t       start_address,
                                                  uint16_t       quantity,
                                                  const uint8_t *coil_values)
{
    modbus_exception_t result = MODBUS_EXCEPTION_NONE;

    for (uint16_t i = 0U; (i < quantity) && (result == MODBUS_EXCEPTION_NONE);
         i++)
    {
        uint16_t byte_index = i / 8U;
        uint16_t bit_index  = i % 8U;
        uint8_t  bit_val =
            (uint8_t)((coil_values[byte_index] >> bit_index) & 0x01U);
        bool     value = (bit_val != 0U);
        uint16_t addr  = (uint16_t)(start_address + i);

        result = modbus_cb_write_single_coil(addr, value);
    }

    return result;
}

/* ==========================================================================
 * Discrete Input Callbacks (FC02)
 * ========================================================================== */

modbus_exception_t modbus_cb_read_discrete_inputs(uint16_t start_address,
                                                  uint16_t quantity,
                                                  uint8_t *input_values)
{
    DataPool_CtxType  *ctx = AppDataPool_GetCtx();
    modbus_exception_t ex  = MODBUS_EXCEPTION_NONE;

    if (quantity == 0U)
    {
        ex = MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE;
    }
    else
    {
        uint16_t end_address = (uint16_t)((start_address + quantity) - 1U);

        if (!ADDR_IN_RANGE_FROM_ZERO(start_address, JERRY_DEVICE_DI_MAX_ADDR) ||
            !ADDR_IN_RANGE_FROM_ZERO(end_address, JERRY_DEVICE_DI_MAX_ADDR))
        {
            ex = MODBUS_EXCEPTION_ILLEGAL_DATA_ADDRESS;
        }
        else
        {
            uint16_t byte_count = (uint16_t)((quantity + 7U) / 8U);
            for (uint16_t i = 0U; i < byte_count; i++)
            {
                input_values[i] = 0U;
            }

            for (uint16_t i = 0U;
                 (i < quantity) && (ex == MODBUS_EXCEPTION_NONE); i++)
            {
                uint16_t addr  = (uint16_t)(start_address + i);
                bool     value = false;

                if (!ADDR_IN_RANGE_FROM_ZERO(addr,
                                             JERRY_DEVICE_DI_DIGITAL_INPUT_7))
                {
                    ex = MODBUS_EXCEPTION_ILLEGAL_DATA_ADDRESS;
                }
                else
                {
                    uint16_t offset =
                        (uint16_t)(addr - JERRY_DEVICE_DI_DIGITAL_INPUT_0);
                    uint32_t ch = (uint32_t)offset;

                    if (BSP_OK !=
                        read_di_and_store(ctx, ch, kDiIds[offset], &value))
                    {
                        ex = MODBUS_EXCEPTION_SLAVE_DEVICE_FAILURE;
                    }
                    else if (value)
                    {
                        uint16_t byte_index = i / 8U;
                        uint16_t bit_index  = i % 8U;
                        input_values[byte_index] |= (uint8_t)(1U << bit_index);
                    }
                    else
                    {
                        /* Input is low; output bit remains cleared. */
                    }
                }
            }
        }
    }

    return ex;
}

/* ==========================================================================
 * Holding Register Callbacks (FC03, FC06, FC16)
 * ========================================================================== */

static void snapshot_hr_volatiles(DataPool_CtxType *ctx, uint16_t start_address,
                                  uint16_t end_address)
{
    if (range_includes(start_address, end_address, JERRY_DEVICE_HR_RTC_YEAR,
                       JERRY_DEVICE_HR_RTC_SECOND))
    {
        App_RTC_TimeTypeDef timeDate;
        if (RTC_Manager_GetTimeAndDate(&timeDate))
        {
            uint16_t year = (uint16_t)timeDate.year;
            year          = (uint16_t)(year + 2000U);
            (void)DataPool_Set_RtcYear(ctx, year);
            (void)DataPool_Set_RtcMonth(ctx, (uint16_t)timeDate.month);
            (void)DataPool_Set_RtcDay(ctx, (uint16_t)timeDate.date);
            (void)DataPool_Set_RtcHour(ctx, (uint16_t)timeDate.hours);
            (void)DataPool_Set_RtcMinute(ctx, (uint16_t)timeDate.minutes);
            (void)DataPool_Set_RtcSecond(ctx, (uint16_t)timeDate.seconds);
        }
    }

    if (range_includes(start_address, end_address,
                       JERRY_DEVICE_HR_SYSTEM_TICK_LOW,
                       JERRY_DEVICE_HR_SYSTEM_TICK_HIGH))
    {
        update_system_tick_in_pool(ctx);
    }

    if (range_includes_pair(start_address, end_address,
                            JERRY_DEVICE_HR_APP_BUILD_NUMBER))
    {
        (void)DataPool_Set_AppBuildNumber(ctx, (uint32_t)APP_BUILD_NUMBER);
    }

    if (range_includes(start_address, end_address, JERRY_DEVICE_HR_ADC_0_VALUE,
                       JERRY_DEVICE_HR_ADC_0_VALUE))
    {
        sample_adc_to_pool(ctx, BSP_ADC1_CHANNEL_A0, DATA_POOL_ID_ADC0RAW);
    }
    if (range_includes(start_address, end_address, JERRY_DEVICE_HR_ADC_1_VALUE,
                       JERRY_DEVICE_HR_ADC_1_VALUE))
    {
        sample_adc_to_pool(ctx, BSP_ADC1_CHANNEL_A1, DATA_POOL_ID_ADC1RAW);
    }
    if (range_includes(start_address, end_address, JERRY_DEVICE_HR_ADC_2_VALUE,
                       JERRY_DEVICE_HR_ADC_2_VALUE))
    {
        sample_adc_to_pool(ctx, BSP_ADC1_CHANNEL_A2, DATA_POOL_ID_ADC2RAW);
    }
    if (range_includes(start_address, end_address, JERRY_DEVICE_HR_ADC_3_VALUE,
                       JERRY_DEVICE_HR_ADC_3_VALUE))
    {
        sample_adc_to_pool(ctx, BSP_ADC1_CHANNEL_A3, DATA_POOL_ID_ADC3RAW);
    }
}

static modbus_exception_t read_single_hr(DataPool_CtxType *ctx, uint16_t addr,
                                         uint16_t *out_reg)
{
    modbus_exception_t        ex      = MODBUS_EXCEPTION_NONE;
    const modbus_reg32_map_t *entry32 = find_hr32_entry(addr);

    if (entry32 != NULL)
    {
        uint16_t word_idx = (uint16_t)(addr - entry32->base_addr);
        if (entry32->is_float)
        {
            ex = read_raw32_word(ctx, entry32->dp_id, word_idx, out_reg);
        }
        else
        {
            uint32_t            uval = 0U;
            DataPool_StatusType st =
                DataPool_Read(ctx, entry32->dp_id, &uval, sizeof(uval));
            ex = dp_status_to_modbus_exception(st);
            if (ex == MODBUS_EXCEPTION_NONE)
            {
                u32_word_to_reg(uval, word_idx, out_reg);
            }
        }
    }
    else
    {
        const modbus_reg16_map_t *entry16 = find_hr16_entry(addr);
        if (entry16 != NULL)
        {
            ex = read_u16_item(ctx, entry16->dp_id, out_reg);
        }
        else
        {
            switch (addr)
            {
                case JERRY_DEVICE_HR_APP_VERSION_MAJOR:
                    (void)DataPool_Set_AppVersionMajor(
                        ctx, (uint16_t)APP_VERSION_MAJOR);
                    *out_reg = (uint16_t)APP_VERSION_MAJOR;
                    break;
                case JERRY_DEVICE_HR_APP_VERSION_MINOR:
                    (void)DataPool_Set_AppVersionMinor(
                        ctx, (uint16_t)APP_VERSION_MINOR);
                    *out_reg = (uint16_t)APP_VERSION_MINOR;
                    break;
                case JERRY_DEVICE_HR_APP_VERSION_PATCH:
                    (void)DataPool_Set_AppVersionPatch(
                        ctx, (uint16_t)APP_VERSION_PATCH);
                    *out_reg = (uint16_t)APP_VERSION_PATCH;
                    break;
                case JERRY_DEVICE_HR_APP_BUILD_NUMBER:
                case JERRY_DEVICE_HR_APP_BUILD_NUMBER + 1U:
                {
                    uint32_t            build_num = 0U;
                    DataPool_StatusType st =
                        DataPool_Get_AppBuildNumber(ctx, &build_num);
                    ex = dp_status_to_modbus_exception(st);
                    if (ex == MODBUS_EXCEPTION_NONE)
                    {
                        uint16_t word_idx =
                            (uint16_t)(addr - JERRY_DEVICE_HR_APP_BUILD_NUMBER);
                        u32_word_to_reg(build_num, word_idx, out_reg);
                    }
                    break;
                }
                default:
                    ex = MODBUS_EXCEPTION_ILLEGAL_DATA_ADDRESS;
                    break;
            }
        }
    }

    return ex;
}

modbus_exception_t modbus_cb_read_holding_registers(uint16_t  start_address,
                                                    uint16_t  quantity,
                                                    uint16_t *register_values)
{
    DataPool_CtxType  *ctx = AppDataPool_GetCtx();
    modbus_exception_t ex  = MODBUS_EXCEPTION_NONE;

    if (quantity == 0U)
    {
        ex = MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE;
    }
    else
    {
        uint16_t end_address = (uint16_t)((start_address + quantity) - 1U);

        if (!ADDR_IN_RANGE_FROM_ZERO(start_address, JERRY_DEVICE_HR_MAX_ADDR) ||
            !ADDR_IN_RANGE_FROM_ZERO(end_address, JERRY_DEVICE_HR_MAX_ADDR))
        {
            ex = MODBUS_EXCEPTION_ILLEGAL_DATA_ADDRESS;
        }
        else
        {
            snapshot_hr_volatiles(ctx, start_address, end_address);

            for (uint16_t i = 0U;
                 (i < quantity) && (ex == MODBUS_EXCEPTION_NONE); i++)
            {
                uint16_t addr = (uint16_t)(start_address + i);
                ex            = read_single_hr(ctx, addr, &register_values[i]);
            }
        }
    }

    return ex;
}

modbus_exception_t modbus_cb_write_single_register(uint16_t address,
                                                   uint16_t value)
{
    DataPool_CtxType         *ctx     = AppDataPool_GetCtx();
    const modbus_reg32_map_t *entry32 = find_hr32_entry(address);
    modbus_exception_t        ex      = MODBUS_EXCEPTION_NONE;

    if (entry32 != NULL)
    {
        uint16_t word_idx = (uint16_t)(address - entry32->base_addr);

        if (entry32->is_float)
        {
            uint8_t             raw[4] = {0U, 0U, 0U, 0U};
            DataPool_StatusType st =
                DataPool_Read(ctx, entry32->dp_id, raw, sizeof(raw));

            ex = dp_status_to_modbus_exception(st);
            if (ex == MODBUS_EXCEPTION_NONE)
            {
                if ((word_idx & 1U) != 0U)
                {
                    raw[2] = (uint8_t)(value & 0xFFU);
                    raw[3] = (uint8_t)(value >> 8U);
                }
                else
                {
                    raw[0] = (uint8_t)(value & 0xFFU);
                    raw[1] = (uint8_t)(value >> 8U);
                }
                st = DataPool_Write(ctx, entry32->dp_id, raw, sizeof(raw));
                ex = dp_status_to_modbus_exception(st);
            }
        }
        else
        {
            uint32_t            uval = 0U;
            DataPool_StatusType st =
                DataPool_Read(ctx, entry32->dp_id, &uval, sizeof(uval));

            ex = dp_status_to_modbus_exception(st);
            if (ex == MODBUS_EXCEPTION_NONE)
            {
                uint32_t word32 = (uint32_t)value;
                if ((word_idx & 1U) != 0U)
                {
                    uval = (uval & 0xFFFF0000UL) | word32;
                }
                else
                {
                    uval = (uval & 0x0000FFFFUL) | (word32 << 16U);
                }
                st = DataPool_Write(ctx, entry32->dp_id, &uval, sizeof(uval));
                ex = dp_status_to_modbus_exception(st);
            }
        }
    }
    else
    {
        switch (address)
        {
            case JERRY_DEVICE_HR_PWM_0_AMPLITUDE:
                ex = update_pwm_channel(ctx, 0U, true, value);
                break;
            case JERRY_DEVICE_HR_PWM_0_PHASE:
                ex = update_pwm_channel(ctx, 0U, false, value);
                break;
            case JERRY_DEVICE_HR_PWM_1_AMPLITUDE:
                ex = update_pwm_channel(ctx, 1U, true, value);
                break;
            case JERRY_DEVICE_HR_PWM_1_PHASE:
                ex = update_pwm_channel(ctx, 1U, false, value);
                break;
            case JERRY_DEVICE_HR_PWM_2_AMPLITUDE:
                ex = update_pwm_channel(ctx, 2U, true, value);
                break;
            case JERRY_DEVICE_HR_PWM_2_PHASE:
                ex = update_pwm_channel(ctx, 2U, false, value);
                break;
            case JERRY_DEVICE_HR_PWM_3_AMPLITUDE:
                ex = update_pwm_channel(ctx, 3U, true, value);
                break;
            case JERRY_DEVICE_HR_PWM_3_PHASE:
                ex = update_pwm_channel(ctx, 3U, false, value);
                break;

            case JERRY_DEVICE_HR_RTC_YEAR:
                ex = write_u16_item(ctx, DATA_POOL_ID_RTCYEAR, value);
                break;
            case JERRY_DEVICE_HR_RTC_MONTH:
                ex = write_u16_item(ctx, DATA_POOL_ID_RTCMONTH, value);
                break;
            case JERRY_DEVICE_HR_RTC_DAY:
                ex = write_u16_item(ctx, DATA_POOL_ID_RTCDAY, value);
                break;
            case JERRY_DEVICE_HR_RTC_HOUR:
                ex = write_u16_item(ctx, DATA_POOL_ID_RTCHOUR, value);
                break;
            case JERRY_DEVICE_HR_RTC_MINUTE:
                ex = write_u16_item(ctx, DATA_POOL_ID_RTCMINUTE, value);
                break;
            case JERRY_DEVICE_HR_RTC_SECOND:
                ex = write_u16_item(ctx, DATA_POOL_ID_RTCSECOND, value);
                break;

            case JERRY_DEVICE_HR_KEY1:
                ex = write_u16_item(ctx, DATA_POOL_ID_KEY1, value);
                break;

            case JERRY_DEVICE_HR_KEY2:
            {
                uint16_t            key1 = 0U;
                DataPool_StatusType st   = DATA_POOL_OK;

                (void)DataPool_Get_Key1(ctx, &key1);
                if ((KEY1_UNLOCK_VALUE == key1) && (KEY2_UNLOCK_VALUE == value))
                {
                    st = save_adc_calibration(ctx);
                }

                (void)DataPool_Set_Key1(ctx, 0U);
                (void)DataPool_Set_Key2(ctx, 0U);

                ex = dp_status_to_modbus_exception(st);
                break;
            }

            /* Version and build number registers are read-only; ignore writes
             * so bulk-write masters spanning these addresses do not fail. */
            case JERRY_DEVICE_HR_APP_VERSION_MAJOR:
            case JERRY_DEVICE_HR_APP_VERSION_MINOR:
            case JERRY_DEVICE_HR_APP_VERSION_PATCH:
            case JERRY_DEVICE_HR_APP_BUILD_NUMBER:
            case JERRY_DEVICE_HR_APP_BUILD_NUMBER + 1U:
                ex = MODBUS_EXCEPTION_NONE;
                break;

            default:
                ex = MODBUS_EXCEPTION_ILLEGAL_DATA_ADDRESS;
                break;
        }
    }

    return ex;
}

modbus_exception_t modbus_cb_write_multiple_registers(
    uint16_t start_address, uint16_t quantity, const uint16_t *register_values)
{
    DataPool_CtxType  *ctx = AppDataPool_GetCtx();
    modbus_exception_t ex  = MODBUS_EXCEPTION_NONE;
    uint16_t           i   = 0U;

    while ((i < quantity) && (ex == MODBUS_EXCEPTION_NONE))
    {
        uint16_t                  addr    = (uint16_t)(start_address + i);
        const modbus_reg32_map_t *entry32 = find_hr32_entry(addr);

        /* Assemble complete 32-bit pairs atomically before DataPool_Write()
         * so intermediate half-word floats cannot trigger NaN/range errors. */
        if ((entry32 != NULL) && (addr == entry32->base_addr) &&
            ((uint16_t)(i + 1U) < quantity))
        {
            uint16_t words[2];
            words[0] = register_values[i];
            words[1] = register_values[i + 1U];

            ex = write_hr32_words(ctx, entry32, words);
            i  = (uint16_t)(i + 2U);
        }
        else
        {
            ex = modbus_cb_write_single_register(addr, register_values[i]);
            i  = (uint16_t)(i + 1U);
        }
    }

    return ex;
}

/* ==========================================================================
 * Input Register Callbacks (FC04)
 * ========================================================================== */

static modbus_exception_t snapshot_ir_volatiles(DataPool_CtxType *ctx,
                                                uint16_t          start_address,
                                                uint16_t          end_address)
{
    modbus_exception_t ex = MODBUS_EXCEPTION_NONE;

    if (range_includes_pair(start_address, end_address,
                            JERRY_DEVICE_IR_ADC_0_CALIBRATED_VALUE))
    {
        ex = sample_calibrated_to_pool(
            ctx, BSP_ADC1_CHANNEL_A0, DATA_POOL_ID_ADC0SCALINGFACTOR,
            DATA_POOL_ID_ADC0OFFSETTERM, DATA_POOL_ID_ADC0DEADZONE,
            DATA_POOL_ID_ADC0CALIBRATEDVALUE);
    }

    if ((ex == MODBUS_EXCEPTION_NONE) &&
        range_includes_pair(start_address, end_address,
                            JERRY_DEVICE_IR_ADC_1_CALIBRATED_VALUE))
    {
        ex = sample_calibrated_to_pool(
            ctx, BSP_ADC1_CHANNEL_A1, DATA_POOL_ID_ADC1SCALINGFACTOR,
            DATA_POOL_ID_ADC1OFFSETTERM, DATA_POOL_ID_ADC1DEADZONE,
            DATA_POOL_ID_ADC1CALIBRATEDVALUE);
    }

    if ((ex == MODBUS_EXCEPTION_NONE) &&
        range_includes_pair(start_address, end_address,
                            JERRY_DEVICE_IR_ADC_2_CALIBRATED_VALUE))
    {
        ex = sample_calibrated_to_pool(
            ctx, BSP_ADC1_CHANNEL_A2, DATA_POOL_ID_ADC2SCALINGFACTOR,
            DATA_POOL_ID_ADC2OFFSETTERM, DATA_POOL_ID_ADC2DEADZONE,
            DATA_POOL_ID_ADC2CALIBRATEDVALUE);
    }

    if ((ex == MODBUS_EXCEPTION_NONE) &&
        range_includes_pair(start_address, end_address,
                            JERRY_DEVICE_IR_ADC_3_CALIBRATED_VALUE))
    {
        ex = sample_calibrated_to_pool(
            ctx, BSP_ADC1_CHANNEL_A3, DATA_POOL_ID_ADC3SCALINGFACTOR,
            DATA_POOL_ID_ADC3OFFSETTERM, DATA_POOL_ID_ADC3DEADZONE,
            DATA_POOL_ID_ADC3CALIBRATEDVALUE);
    }

    if ((ex == MODBUS_EXCEPTION_NONE) &&
        range_includes_pair(start_address, end_address,
                            JERRY_DEVICE_IR_APP_BUILD_NUMBER))
    {
        (void)DataPool_Set_AppBuildNumber(ctx, (uint32_t)APP_BUILD_NUMBER);
    }

    return ex;
}

static modbus_exception_t read_single_ir(DataPool_CtxType *ctx, uint16_t addr,
                                         uint16_t *out_reg)
{
    modbus_exception_t ex = MODBUS_EXCEPTION_NONE;

    switch (addr)
    {
        case JERRY_DEVICE_IR_ADC_0_VALUE:
            ex = read_u16_item(ctx, DATA_POOL_ID_ADC0RAW, out_reg);
            break;
        case JERRY_DEVICE_IR_ADC_1_VALUE:
            ex = read_u16_item(ctx, DATA_POOL_ID_ADC1RAW, out_reg);
            break;
        case JERRY_DEVICE_IR_ADC_2_VALUE:
            ex = read_u16_item(ctx, DATA_POOL_ID_ADC2RAW, out_reg);
            break;
        case JERRY_DEVICE_IR_ADC_3_VALUE:
            ex = read_u16_item(ctx, DATA_POOL_ID_ADC3RAW, out_reg);
            break;
        case JERRY_DEVICE_IR_ADC_0_CALIBRATED_VALUE:
        case JERRY_DEVICE_IR_ADC_0_CALIBRATED_VALUE + 1U:
        {
            uint16_t word_idx =
                (uint16_t)(addr - JERRY_DEVICE_IR_ADC_0_CALIBRATED_VALUE);
            ex = read_raw32_word(ctx, DATA_POOL_ID_ADC0CALIBRATEDVALUE,
                                 word_idx, out_reg);
            break;
        }
        case JERRY_DEVICE_IR_ADC_1_CALIBRATED_VALUE:
        case JERRY_DEVICE_IR_ADC_1_CALIBRATED_VALUE + 1U:
        {
            uint16_t word_idx =
                (uint16_t)(addr - JERRY_DEVICE_IR_ADC_1_CALIBRATED_VALUE);
            ex = read_raw32_word(ctx, DATA_POOL_ID_ADC1CALIBRATEDVALUE,
                                 word_idx, out_reg);
            break;
        }
        case JERRY_DEVICE_IR_ADC_2_CALIBRATED_VALUE:
        case JERRY_DEVICE_IR_ADC_2_CALIBRATED_VALUE + 1U:
        {
            uint16_t word_idx =
                (uint16_t)(addr - JERRY_DEVICE_IR_ADC_2_CALIBRATED_VALUE);
            ex = read_raw32_word(ctx, DATA_POOL_ID_ADC2CALIBRATEDVALUE,
                                 word_idx, out_reg);
            break;
        }
        case JERRY_DEVICE_IR_ADC_3_CALIBRATED_VALUE:
        case JERRY_DEVICE_IR_ADC_3_CALIBRATED_VALUE + 1U:
        {
            uint16_t word_idx =
                (uint16_t)(addr - JERRY_DEVICE_IR_ADC_3_CALIBRATED_VALUE);
            ex = read_raw32_word(ctx, DATA_POOL_ID_ADC3CALIBRATEDVALUE,
                                 word_idx, out_reg);
            break;
        }
        case JERRY_DEVICE_IR_APP_VERSION_MAJOR:
            (void)DataPool_Set_AppVersionMajor(ctx,
                                               (uint16_t)APP_VERSION_MAJOR);
            *out_reg = (uint16_t)APP_VERSION_MAJOR;
            break;
        case JERRY_DEVICE_IR_APP_VERSION_MINOR:
            (void)DataPool_Set_AppVersionMinor(ctx,
                                               (uint16_t)APP_VERSION_MINOR);
            *out_reg = (uint16_t)APP_VERSION_MINOR;
            break;
        case JERRY_DEVICE_IR_APP_VERSION_PATCH:
            (void)DataPool_Set_AppVersionPatch(ctx,
                                               (uint16_t)APP_VERSION_PATCH);
            *out_reg = (uint16_t)APP_VERSION_PATCH;
            break;
        case JERRY_DEVICE_IR_APP_BUILD_NUMBER:
        case JERRY_DEVICE_IR_APP_BUILD_NUMBER + 1U:
        {
            uint32_t build_num = 0U;
            ex                 = dp_status_to_modbus_exception(
                DataPool_Get_AppBuildNumber(ctx, &build_num));
            if (ex == MODBUS_EXCEPTION_NONE)
            {
                uint16_t word_idx =
                    (uint16_t)(addr - JERRY_DEVICE_IR_APP_BUILD_NUMBER);
                u32_word_to_reg(build_num, word_idx, out_reg);
            }
            break;
        }
        default:
            ex = MODBUS_EXCEPTION_ILLEGAL_DATA_ADDRESS;
            break;
    }

    return ex;
}

modbus_exception_t modbus_cb_read_input_registers(uint16_t  start_address,
                                                  uint16_t  quantity,
                                                  uint16_t *register_values)
{
    DataPool_CtxType  *ctx = AppDataPool_GetCtx();
    modbus_exception_t ex  = MODBUS_EXCEPTION_NONE;

    if (quantity == 0U)
    {
        ex = MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE;
    }
    else
    {
        uint16_t end_address = (uint16_t)((start_address + quantity) - 1U);

        if (!ADDR_IN_RANGE_FROM_ZERO(start_address, JERRY_DEVICE_IR_MAX_ADDR) ||
            !ADDR_IN_RANGE_FROM_ZERO(end_address, JERRY_DEVICE_IR_MAX_ADDR))
        {
            ex = MODBUS_EXCEPTION_ILLEGAL_DATA_ADDRESS;
        }
        else
        {
            ex = snapshot_ir_volatiles(ctx, start_address, end_address);

            for (uint16_t i = 0U;
                 (i < quantity) && (ex == MODBUS_EXCEPTION_NONE); i++)
            {
                uint16_t addr = (uint16_t)(start_address + i);
                ex            = read_single_ir(ctx, addr, &register_values[i]);
            }
        }
    }

    return ex;
}
