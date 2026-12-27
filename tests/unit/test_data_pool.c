/**
 * @file test_data_pool.c
 * @brief Unity unit tests for the Central Data Pool module.
 *
 * Organized into two sections:
 *  1. Usage-based tests: realistic lifecycle, read/write, typed helpers,
 *     NVM persistence & reboot, SW-ECC auto-scrubbing & fail-closed recovery,
 *     HW-ECC / STM32 RAMCFG ISR simulation, and multi-type bounds enforcement.
 *  2. Negative test cases: uninitialized contexts, NULL pointers, invalid
 *     descriptors, invalid IDs, buffer size mismatches, NaN/Inf/out-of-range
 *     writes, persistence misuse, NVM I/O & corruption faults, mutex lock
 *     failures, and out-of-pool HW ECC reports.
 *
 * @copyright Copyright (c) 2026
 */

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "data_pool.h"
#include "test_data_pool_mocks.h"
#include "unity.h"

/* ========================================================================== */
/*                 Local Helpers                                              */
/* ========================================================================== */

/**
 * @brief Initialize a Data Pool context using the generated default manifest.
 */
static void InitDefaultPool(DataPool_CtxType *ctx)
{
    const DataPool_ConfigType *cfg = DataPool_GetDefaultConfig();
    TEST_ASSERT_NOT_NULL(cfg);
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_Init(ctx, cfg));
}

/* ========================================================================== */
/*                 SECTION 1: USAGE-BASED TESTS                               */
/* ========================================================================== */

/**
 * @brief Cold boot with blank NVM loads compile-time defaults and marks items
 *        DATA_POOL_HEALTH_DEFAULT with zero error statistics.
 */
void test_dp_usage_cold_boot_defaults(void)
{
    DataPool_CtxType    ctx;
    uint16_t            adc_raw = 0xFFFFU;
    float               scale   = 0.0F;
    DataPool_HealthType health  = DATA_POOL_HEALTH_CORRUPT;
    DataPool_StatsType  stats;

    InitDefaultPool(&ctx);

    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_Get_Adc0Raw(&ctx, &adc_raw));
    TEST_ASSERT_EQUAL_UINT16(0U, adc_raw);

    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_Get_Adc0ScalingFactor(&ctx, &scale));
    TEST_ASSERT_FLOAT_WITHIN(1e-6F, 1.0F, scale);

    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_OK, DataPool_GetHealth(&ctx, DATA_POOL_ID_ADC0RAW, &health));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_HEALTH_DEFAULT, health);

    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_OK,
        DataPool_GetHealth(&ctx, DATA_POOL_ID_ADC0SCALINGFACTOR, &health));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_HEALTH_DEFAULT, health);

    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_GetStats(&ctx, &stats));
    TEST_ASSERT_EQUAL_UINT32(0U, stats.sw_ecc_corrected);
    TEST_ASSERT_EQUAL_UINT32(0U, stats.sw_ecc_uncorrectable);
    TEST_ASSERT_EQUAL_UINT32(0U, stats.hw_ecc_single_bit);
    TEST_ASSERT_EQUAL_UINT32(0U, stats.hw_ecc_double_bit);
    TEST_ASSERT_EQUAL_UINT32(0U, stats.nvm_errors);
    TEST_ASSERT_EQUAL_UINT32(0U, MockDataPool_GetFaultCount());
}

/**
 * @brief Typical runtime usage with both core Read/Write APIs and generated
 *        typed inline getters/setters, including exact min/max bounds.
 */
void test_dp_usage_read_write_and_typed_helpers(void)
{
    DataPool_CtxType    ctx;
    uint16_t            adc_val = 0U;
    float               scale   = 0.0F;
    DataPool_HealthType health  = DATA_POOL_HEALTH_DEFAULT;

    InitDefaultPool(&ctx);

    /* Write and read back via generated typed helpers */
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_Set_Adc0Raw(&ctx, 4095U));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_Get_Adc0Raw(&ctx, &adc_val));
    TEST_ASSERT_EQUAL_UINT16(4095U, adc_val);

    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_OK, DataPool_GetHealth(&ctx, DATA_POOL_ID_ADC0RAW, &health));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_HEALTH_OK, health);

    /* Exact lower bound (0.01f) */
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_Set_Adc0ScalingFactor(&ctx, 0.01F));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_Get_Adc0ScalingFactor(&ctx, &scale));
    TEST_ASSERT_FLOAT_WITHIN(1e-6F, 0.01F, scale);

    /* Exact upper bound (100.0f) */
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_Set_Adc0ScalingFactor(&ctx, 100.0F));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_Get_Adc0ScalingFactor(&ctx, &scale));
    TEST_ASSERT_FLOAT_WITHIN(1e-5F, 100.0F, scale);

    /* Core untyped Read/Write APIs */
    scale = 23.45F;
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_Write(&ctx, DATA_POOL_ID_ADC0SCALINGFACTOR,
                                         &scale, sizeof(scale)));
    scale = 0.0F;
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_Read(&ctx, DATA_POOL_ID_ADC0SCALINGFACTOR,
                                        &scale, sizeof(scale)));
    TEST_ASSERT_FLOAT_WITHIN(1e-5F, 23.45F, scale);
}

/**
 * @brief Save persistent calibration parameter to NVM, simulate power cycle
 *        (wipe RAM + re-init), and verify saved value is restored from NVM.
 */
void test_dp_usage_persistence_and_reboot_restore(void)
{
    DataPool_CtxType           ctx;
    const DataPool_ConfigType *cfg   = DataPool_GetDefaultConfig();
    float                      scale = 0.0F;
    uint16_t                   raw   = 0U;
    DataPool_HealthType        health;

    InitDefaultPool(&ctx);

    /* Modify both non-persistent and persistent items */
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_Set_Adc0Raw(&ctx, 1234U));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_Set_Adc0ScalingFactor(&ctx, 3.75F));

    /* Explicitly persist scaling factor */
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_Save(&ctx, DATA_POOL_ID_ADC0SCALINGFACTOR));
    TEST_ASSERT_EQUAL_UINT32(1U, MockDataPool_GetNvmWriteCount());

    /* Simulate power-off: wipe backing RAM and zero runtime context */
    (void)memset(cfg->descriptors[DATA_POOL_ID_ADC0RAW].ram_ptr, 0xFF,
                 cfg->descriptors[DATA_POOL_ID_ADC0RAW].ram_size_bytes);
    (void)memset(
        cfg->descriptors[DATA_POOL_ID_ADC0SCALINGFACTOR].ram_ptr, 0xFF,
        cfg->descriptors[DATA_POOL_ID_ADC0SCALINGFACTOR].ram_size_bytes);
    (void)memset(&ctx, 0, sizeof(ctx));

    /* Warm reboot */
    InitDefaultPool(&ctx);

    /* Non-persistent item returns to default */
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_Get_Adc0Raw(&ctx, &raw));
    TEST_ASSERT_EQUAL_UINT16(0U, raw);
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_OK, DataPool_GetHealth(&ctx, DATA_POOL_ID_ADC0RAW, &health));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_HEALTH_DEFAULT, health);

    /* Persistent item restored from NVM with HEALTH_OK */
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_Get_Adc0ScalingFactor(&ctx, &scale));
    TEST_ASSERT_FLOAT_WITHIN(1e-6F, 3.75F, scale);
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_OK,
        DataPool_GetHealth(&ctx, DATA_POOL_ID_ADC0SCALINGFACTOR, &health));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_HEALTH_OK, health);
}

/**
 * @brief Dirty tracking with SaveAllDirty(): only modified persistent items
 *        trigger NVM writes, and clean pools perform zero NVM writes.
 */
void test_dp_usage_save_all_dirty_tracking(void)
{
    DataPool_CtxType ctx;

    InitDefaultPool(&ctx);

    /* Clean pool after boot -> 0 writes */
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_SaveAllDirty(&ctx));
    TEST_ASSERT_EQUAL_UINT32(0U, MockDataPool_GetNvmWriteCount());

    /* Writing non-persistent item does NOT trigger NVM write */
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_Set_Adc0Raw(&ctx, 500U));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_SaveAllDirty(&ctx));
    TEST_ASSERT_EQUAL_UINT32(0U, MockDataPool_GetNvmWriteCount());

    /* Writing persistent item marks it dirty -> SaveAllDirty writes once */
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_Set_Adc0ScalingFactor(&ctx, 4.5F));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_SaveAllDirty(&ctx));
    TEST_ASSERT_EQUAL_UINT32(1U, MockDataPool_GetNvmWriteCount());

    /* Second SaveAllDirty without modifications -> still 1 total write */
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_SaveAllDirty(&ctx));
    TEST_ASSERT_EQUAL_UINT32(1U, MockDataPool_GetNvmWriteCount());

    /* ResetToDefault on persistent item marks it dirty again */
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_OK,
        DataPool_ResetToDefault(&ctx, DATA_POOL_ID_ADC0SCALINGFACTOR));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_SaveAllDirty(&ctx));
    TEST_ASSERT_EQUAL_UINT32(2U, MockDataPool_GetNvmWriteCount());
}

/**
 * @brief ReloadFromNvm discards unsaved RAM modifications and restores last
 *        saved NVM value, clearing dirty flag.
 */
void test_dp_usage_reload_from_nvm_discards_unsaved_ram(void)
{
    DataPool_CtxType ctx;
    float            scale = 0.0F;

    InitDefaultPool(&ctx);

    /* Save baseline calibration value */
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_Set_Adc0ScalingFactor(&ctx, 9.25F));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_Save(&ctx, DATA_POOL_ID_ADC0SCALINGFACTOR));
    TEST_ASSERT_EQUAL_UINT32(1U, MockDataPool_GetNvmWriteCount());

    /* Modify in RAM without saving */
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_Set_Adc0ScalingFactor(&ctx, 50.0F));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_Get_Adc0ScalingFactor(&ctx, &scale));
    TEST_ASSERT_FLOAT_WITHIN(1e-5F, 50.0F, scale);

    /* Roll back from NVM */
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_OK,
        DataPool_ReloadFromNvm(&ctx, DATA_POOL_ID_ADC0SCALINGFACTOR));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_Get_Adc0ScalingFactor(&ctx, &scale));
    TEST_ASSERT_FLOAT_WITHIN(1e-5F, 9.25F, scale);

    /* Reload cleared dirty flag -> SaveAllDirty performs no new writes */
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_SaveAllDirty(&ctx));
    TEST_ASSERT_EQUAL_UINT32(1U, MockDataPool_GetNvmWriteCount());
}

/**
 * @brief ResetToDefault restores default values for both non-persistent and
 *        persistent items and sets health to DATA_POOL_HEALTH_DEFAULT.
 */
void test_dp_usage_reset_to_default(void)
{
    DataPool_CtxType    ctx;
    uint16_t            adc_raw = 0U;
    float               scale   = 0.0F;
    DataPool_HealthType health;

    InitDefaultPool(&ctx);

    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_Set_Adc0Raw(&ctx, 777U));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_Set_Adc0ScalingFactor(&ctx, 12.5F));

    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_ResetToDefault(&ctx, DATA_POOL_ID_ADC0RAW));
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_OK,
        DataPool_ResetToDefault(&ctx, DATA_POOL_ID_ADC0SCALINGFACTOR));

    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_Get_Adc0Raw(&ctx, &adc_raw));
    TEST_ASSERT_EQUAL_UINT16(0U, adc_raw);
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_Get_Adc0ScalingFactor(&ctx, &scale));
    TEST_ASSERT_FLOAT_WITHIN(1e-6F, 1.0F, scale);

    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_OK, DataPool_GetHealth(&ctx, DATA_POOL_ID_ADC0RAW, &health));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_HEALTH_DEFAULT, health);

    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_OK,
        DataPool_GetHealth(&ctx, DATA_POOL_ID_ADC0SCALINGFACTOR, &health));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_HEALTH_DEFAULT, health);
}

/**
 * @brief SW-ECC single-bit RAM flip: first Read() corrects the value, returns
 *        DATA_POOL_OK_CORRECTED, emits fault event, increments counter, and
 *        auto-scrubs RAM so the second Read() returns DATA_POOL_OK.
 */
void test_dp_usage_sw_ecc_single_bit_ram_autoscrub(void)
{
#if (DATA_POOL_TARGET_HAS_HW_ECC_RAM == 0)
    /* SW-ECC-only test: skipped in the HW ECC build variant */
    DataPool_CtxType             ctx;
    const DataPool_ConfigType   *cfg = DataPool_GetDefaultConfig();
    const DataPool_ItemDescType *desc =
        &cfg->descriptors[DATA_POOL_ID_ADC0SCALINGFACTOR];
    float                   scale = 0.0F;
    DataPool_StatsType      stats;
    DataPool_FaultEventType fault;

    InitDefaultPool(&ctx);
    TEST_ASSERT_EQUAL_INT(DATA_POOL_PROT_SW_ECC, desc->protection_class);

    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_Set_Adc0ScalingFactor(&ctx, 42.25F));

    /* Inject 1-bit upset into backing RAM codeword */
    desc->ram_ptr[0] ^= (uint8_t)(1U << 3U);

    /* First read corrects and scrubs RAM */
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK_CORRECTED,
                          DataPool_Get_Adc0ScalingFactor(&ctx, &scale));
    TEST_ASSERT_FLOAT_WITHIN(1e-5F, 42.25F, scale);

    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_GetStats(&ctx, &stats));
    TEST_ASSERT_EQUAL_UINT32(1U, stats.sw_ecc_corrected);
    TEST_ASSERT_EQUAL_UINT32(0U, stats.sw_ecc_uncorrectable);

    TEST_ASSERT_EQUAL_UINT32(1U, MockDataPool_GetFaultCount());
    TEST_ASSERT_TRUE(MockDataPool_GetFaultAt(0U, &fault));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ID_ADC0SCALINGFACTOR, fault.id);
    TEST_ASSERT_EQUAL_INT(DATA_POOL_MEM_RAM, fault.source);
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ECC_SINGLE_BIT, fault.severity);
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK_CORRECTED, fault.status);

    /* Second read must be completely clean because RAM was auto-scrubbed */
    scale = 0.0F;
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_Get_Adc0ScalingFactor(&ctx, &scale));
    TEST_ASSERT_FLOAT_WITHIN(1e-5F, 42.25F, scale);
    TEST_ASSERT_EQUAL_UINT32(1U, MockDataPool_GetFaultCount());
#else
    TEST_IGNORE_MESSAGE(
        "Skipped: SW ECC autoscrub N/A in HW ECC build");
#endif
}

/**
 * @brief SW-ECC double-bit RAM corruption fails closed (out_buf untouched,
 *        health set CORRUPT, Save rejected) and recovers cleanly via Write,
 *        ReloadFromNvm, or ResetToDefault.
 */
void test_dp_usage_sw_ecc_double_bit_fail_closed_and_recovery(void)
{
#if (DATA_POOL_TARGET_HAS_HW_ECC_RAM == 0)
    DataPool_CtxType             ctx;
    const DataPool_ConfigType   *cfg = DataPool_GetDefaultConfig();
    const DataPool_ItemDescType *desc =
        &cfg->descriptors[DATA_POOL_ID_ADC0SCALINGFACTOR];
    float                   scale = -999.0F;
    DataPool_HealthType     health;
    DataPool_StatsType      stats;
    DataPool_FaultEventType fault;

    InitDefaultPool(&ctx);

    /* Save a clean value to NVM first */
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_Set_Adc0ScalingFactor(&ctx, 15.5F));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_Save(&ctx, DATA_POOL_ID_ADC0SCALINGFACTOR));

    /* --- Recovery path 1: ReloadFromNvm --- */
    desc->ram_ptr[1] ^= (uint8_t)((1U << 0U) | (1U << 4U));

    scale = -999.0F;
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_CORRUPT,
                          DataPool_Get_Adc0ScalingFactor(&ctx, &scale));
    /* Fail-closed: caller buffer must remain untouched */
    TEST_ASSERT_FLOAT_WITHIN(1e-6F, -999.0F, scale);

    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_OK,
        DataPool_GetHealth(&ctx, DATA_POOL_ID_ADC0SCALINGFACTOR, &health));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_HEALTH_CORRUPT, health);

    /* Subsequent Read and Save must also reject corrupt item */
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_CORRUPT,
                          DataPool_Get_Adc0ScalingFactor(&ctx, &scale));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_CORRUPT,
                          DataPool_Save(&ctx, DATA_POOL_ID_ADC0SCALINGFACTOR));

    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_GetStats(&ctx, &stats));
    TEST_ASSERT_EQUAL_UINT32(1U, stats.sw_ecc_uncorrectable);

    TEST_ASSERT_TRUE(MockDataPool_GetFaultAt(0U, &fault));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_MEM_RAM, fault.source);
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ECC_DOUBLE_BIT, fault.severity);
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_CORRUPT, fault.status);

    /* Recover by reloading valid copy from NVM */
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_OK,
        DataPool_ReloadFromNvm(&ctx, DATA_POOL_ID_ADC0SCALINGFACTOR));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_Get_Adc0ScalingFactor(&ctx, &scale));
    TEST_ASSERT_FLOAT_WITHIN(1e-5F, 15.5F, scale);

    /* --- Recovery path 2: Valid Write --- */
    desc->ram_ptr[2] ^= (uint8_t)((1U << 1U) | (1U << 6U));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_CORRUPT,
                          DataPool_Get_Adc0ScalingFactor(&ctx, &scale));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_Set_Adc0ScalingFactor(&ctx, 22.0F));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_Get_Adc0ScalingFactor(&ctx, &scale));
    TEST_ASSERT_FLOAT_WITHIN(1e-5F, 22.0F, scale);

    /* --- Recovery path 3: ResetToDefault --- */
    desc->ram_ptr[3] ^= (uint8_t)((1U << 2U) | (1U << 5U));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_CORRUPT,
                          DataPool_Get_Adc0ScalingFactor(&ctx, &scale));
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_OK,
        DataPool_ResetToDefault(&ctx, DATA_POOL_ID_ADC0SCALINGFACTOR));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_Get_Adc0ScalingFactor(&ctx, &scale));
    TEST_ASSERT_FLOAT_WITHIN(1e-6F, 1.0F, scale);
#else
    TEST_IGNORE_MESSAGE(
        "Skipped: SW ECC fail-closed N/A in HW ECC build");
#endif
}

/**
 * @brief NVM single-bit corruption on boot is recovered, marks item
 *        HEALTH_CORRECTED + needs_nvm_scrub, and SaveAllDirty scrubs NVM clean.
 */
void test_dp_usage_nvm_single_bit_boot_and_scrub(void)
{
    DataPool_CtxType           ctx;
    const DataPool_ConfigType *cfg = DataPool_GetDefaultConfig();
    uint32_t nvm_key = cfg->descriptors[DATA_POOL_ID_ADC0SCALINGFACTOR].nvm_key;
    float    scale   = 0.0F;
    DataPool_HealthType     health;
    DataPool_StatsType      stats;
    DataPool_FaultEventType fault;

    InitDefaultPool(&ctx);

    /* Save clean value to NVM */
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_Set_Adc0ScalingFactor(&ctx, 5.5F));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_Save(&ctx, DATA_POOL_ID_ADC0SCALINGFACTOR));
    TEST_ASSERT_EQUAL_UINT32(1U, MockDataPool_GetNvmWriteCount());

    /* Flip 1 bit in NVM storage */
    TEST_ASSERT_TRUE(MockDataPool_FlipNvmBit(nvm_key, 0U, 2U));

    /* Reboot: Init loads from NVM, corrects 1-bit error, flags NVM scrub */
    MockDataPool_ClearFaults();
    InitDefaultPool(&ctx);

    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_Get_Adc0ScalingFactor(&ctx, &scale));
    TEST_ASSERT_FLOAT_WITHIN(1e-5F, 5.5F, scale);

    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_OK,
        DataPool_GetHealth(&ctx, DATA_POOL_ID_ADC0SCALINGFACTOR, &health));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_HEALTH_CORRECTED, health);

    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_GetStats(&ctx, &stats));
    TEST_ASSERT_EQUAL_UINT32(1U, stats.sw_ecc_corrected);

    TEST_ASSERT_EQUAL_UINT32(1U, MockDataPool_GetFaultCount());
    TEST_ASSERT_TRUE(MockDataPool_GetFaultAt(0U, &fault));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_MEM_NVM, fault.source);
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ECC_SINGLE_BIT, fault.severity);
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK_CORRECTED, fault.status);

    /* SaveAllDirty must scrub NVM even though item was not written in RAM */
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_SaveAllDirty(&ctx));
    TEST_ASSERT_EQUAL_UINT32(2U, MockDataPool_GetNvmWriteCount());

    /* Subsequent reboot sees completely clean NVM (HEALTH_OK, 0 faults) */
    MockDataPool_ClearFaults();
    InitDefaultPool(&ctx);
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_OK,
        DataPool_GetHealth(&ctx, DATA_POOL_ID_ADC0SCALINGFACTOR, &health));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_HEALTH_OK, health);
    TEST_ASSERT_EQUAL_UINT32(0U, MockDataPool_GetFaultCount());
}

/**
 * @brief Save() on a SW-ECC item with a 1-bit RAM flip corrects & scrubs RAM,
 *        writes clean data to NVM, and returns DATA_POOL_OK_CORRECTED.
 */
void test_dp_usage_save_corrects_single_bit_ram_error(void)
{
#if (DATA_POOL_TARGET_HAS_HW_ECC_RAM == 0)
    DataPool_CtxType             ctx;
    const DataPool_ConfigType   *cfg = DataPool_GetDefaultConfig();
    const DataPool_ItemDescType *desc =
        &cfg->descriptors[DATA_POOL_ID_ADC0SCALINGFACTOR];
    float scale = 0.0F;

    InitDefaultPool(&ctx);
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_Set_Adc0ScalingFactor(&ctx, 8.75F));

    /* Flip 1 bit in RAM before Save() */
    desc->ram_ptr[4] ^= (uint8_t)(1U << 5U);

    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK_CORRECTED,
                          DataPool_Save(&ctx, DATA_POOL_ID_ADC0SCALINGFACTOR));
    TEST_ASSERT_EQUAL_UINT32(1U, MockDataPool_GetNvmWriteCount());

    /* Verify NVM holds the clean corrected value */
    InitDefaultPool(&ctx);
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_Get_Adc0ScalingFactor(&ctx, &scale));
    TEST_ASSERT_FLOAT_WITHIN(1e-5F, 8.75F, scale);
#else
    TEST_IGNORE_MESSAGE(
        "Skipped: SW ECC save-correct N/A in HW ECC build");
#endif
}

/**
 * @brief Simulate the STM32H563 RAMCFG HW ECC ISR workflow (single/double
 *        error callbacks -> DataPool_ReportHwEccError) with a
 *        DATA_POOL_PROT_HW_ECC item:
 *        - Single-bit RAMCFG interrupt with exact address -> logged, readable
 *        - Double-bit RAMCFG interrupt with exact address -> item marked
 *          CORRUPT while sibling item stays healthy; recovered via Write()
 *        - Addressless double-bit RAM/NVM interrupts -> domain-wide fail-safe
 */
void test_dp_usage_hw_ecc_ramcfg_isr_simulation(void)
{
    static uint8_t       s_ram_none[4]  = {0U};
    static uint8_t       s_ram_hwecc[4] = {0U};
    static const uint8_t s_def0[4]      = {0x55U, 0xAAU, 0x55U, 0xAAU};
    static const uint8_t s_def1[4]      = {0x55U, 0xAAU, 0x55U, 0xAAU};

    const DataPool_ItemDescType descs[2] = {
        {
            .id               = (DataPool_IdType)0,
            .data_type        = DATA_POOL_TYPE_UINT32,
            .size_bytes       = 4U,
            .ram_size_bytes   = 4U,
            .protection_class = DATA_POOL_PROT_NONE,
            .persistent       = false,
            .nvm_key          = 0U,
            .ram_ptr          = s_ram_none,
            .default_ptr      = s_def0,
            .bounds           = {.has_bounds = false},
        },
        {
            .id               = (DataPool_IdType)1,
            .data_type        = DATA_POOL_TYPE_UINT32,
            .size_bytes       = 4U,
            .ram_size_bytes   = 4U,
            .protection_class = DATA_POOL_PROT_HW_ECC,
            .persistent       = true,
            .nvm_key          = 200U,
            .ram_ptr          = s_ram_hwecc,
            .default_ptr      = s_def1,
            .bounds           = {.has_bounds = false},
        },
    };
    const DataPool_ConfigType cfg = {
        .descriptors      = descs,
        .descriptor_count = 2U,
    };

    DataPool_CtxType        ctx;
    uint32_t                val_in  = 0xAA55AA55UL;
    uint32_t                val_out = 0UL;
    DataPool_HealthType     health;
    DataPool_StatsType      stats;
    DataPool_HwEccEventType ev;
    DataPool_FaultEventType fault;

    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_Init(&ctx, &cfg));
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_OK,
        DataPool_Write(&ctx, (DataPool_IdType)1, &val_in, sizeof(val_in)));

    /* 1. RAMCFG Single-bit ECC ISR with exact SRAM3 address */
    ev.source     = DATA_POOL_MEM_RAM;
    ev.severity   = DATA_POOL_ECC_SINGLE_BIT;
    ev.fault_addr = (uintptr_t)s_ram_hwecc;
    ev.has_addr   = true;

    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_ReportHwEccError(&ctx, &ev));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_GetStats(&ctx, &stats));
    TEST_ASSERT_EQUAL_UINT32(1U, stats.hw_ecc_single_bit);
    TEST_ASSERT_EQUAL_UINT32(0U, stats.hw_ecc_double_bit);

    /* Item remains readable after HW single-bit correction */
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_OK,
        DataPool_Read(&ctx, (DataPool_IdType)1, &val_out, sizeof(val_out)));
    TEST_ASSERT_EQUAL_HEX32(0xAA55AA55UL, val_out);

    /* 2. RAMCFG Double-bit ECC ISR targeting byte offset +2 inside item 1 */
    MockDataPool_ClearFaults();
    ev.source     = DATA_POOL_MEM_RAM;
    ev.severity   = DATA_POOL_ECC_DOUBLE_BIT;
    ev.fault_addr = (uintptr_t)(&s_ram_hwecc[2]);
    ev.has_addr   = true;

    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_ReportHwEccError(&ctx, &ev));

    /* Item 1 is now CORRUPT; Read fails closed and preserves caller buffer */
    val_out = 0xDEADBEEFUL;
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_ERR_CORRUPT,
        DataPool_Read(&ctx, (DataPool_IdType)1, &val_out, sizeof(val_out)));
    TEST_ASSERT_EQUAL_HEX32(0xDEADBEEFUL, val_out);

    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_OK, DataPool_GetHealth(&ctx, (DataPool_IdType)1, &health));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_HEALTH_CORRUPT, health);

    /* Sibling item 0 is unaffected */
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_OK, DataPool_GetHealth(&ctx, (DataPool_IdType)0, &health));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_HEALTH_DEFAULT, health);

    TEST_ASSERT_TRUE(MockDataPool_GetFaultAt(0U, &fault));
    TEST_ASSERT_EQUAL_INT((DataPool_IdType)1, fault.id);
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ECC_DOUBLE_BIT, fault.severity);
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_CORRUPT, fault.status);

    /* Recovery: valid Write clears hw_fault_flags */
    val_in = 0x12345678UL;
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_OK,
        DataPool_Write(&ctx, (DataPool_IdType)1, &val_in, sizeof(val_in)));
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_OK,
        DataPool_Read(&ctx, (DataPool_IdType)1, &val_out, sizeof(val_out)));
    TEST_ASSERT_EQUAL_HEX32(0x12345678UL, val_out);

    /* 3. Addressless RAM double-bit ISR: marks all HW_ECC items CORRUPT,
     *    leaves PROT_NONE items healthy. */
    MockDataPool_ClearFaults();
    ev.source     = DATA_POOL_MEM_RAM;
    ev.severity   = DATA_POOL_ECC_DOUBLE_BIT;
    ev.fault_addr = 0U;
    ev.has_addr   = false;

    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_ReportHwEccError(&ctx, &ev));
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_OK, DataPool_GetHealth(&ctx, (DataPool_IdType)1, &health));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_HEALTH_CORRUPT, health);
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_OK, DataPool_GetHealth(&ctx, (DataPool_IdType)0, &health));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_HEALTH_DEFAULT, health);

    TEST_ASSERT_TRUE(MockDataPool_GetFaultAt(0U, &fault));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ID_MAX, fault.id);

    /* Recover item 1, then test addressless NVM double-bit ISR */
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_ResetToDefault(&ctx, (DataPool_IdType)1));
    ev.source   = DATA_POOL_MEM_NVM;
    ev.severity = DATA_POOL_ECC_DOUBLE_BIT;
    ev.has_addr = false;

    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_ReportHwEccError(&ctx, &ev));
    /* Persistent item 1 marked CORRUPT; non-persistent item 0 unaffected */
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_OK, DataPool_GetHealth(&ctx, (DataPool_IdType)1, &health));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_HEALTH_CORRUPT, health);
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_OK, DataPool_GetHealth(&ctx, (DataPool_IdType)0, &health));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_HEALTH_DEFAULT, health);

    /* 4. Addressless single-bit ISR increments stat without corrupting */
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_ResetToDefault(&ctx, (DataPool_IdType)1));
    ev.source   = DATA_POOL_MEM_RAM;
    ev.severity = DATA_POOL_ECC_SINGLE_BIT;
    ev.has_addr = false;

    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_ReportHwEccError(&ctx, &ev));
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_OK, DataPool_GetHealth(&ctx, (DataPool_IdType)1, &health));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_HEALTH_DEFAULT, health);
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_GetStats(&ctx, &stats));
    TEST_ASSERT_EQUAL_UINT32(2U, stats.hw_ecc_single_bit);
    TEST_ASSERT_EQUAL_UINT32(3U, stats.hw_ecc_double_bit);
}

/**
 * @brief Verify signed/unsigned integer types (INT8/16/32, UINT8/16/32)
 *        with min/max bounds, plus BOOL and BYTES payloads.
 */
void test_dp_usage_all_data_types_and_bounds(void)
{
    DataPool_CtxType ctx;

    /* --- INT8 & UINT8 with bounds --- */
    {
        uint8_t               ram_i8[1] = {0U};
        uint8_t               ram_u8[1] = {0U};
        const uint8_t         def_i8[1] = {0U};
        const uint8_t         def_u8[1] = {10U};
        DataPool_ItemDescType descs[2]  = {
            {
                .id               = (DataPool_IdType)0,
                .data_type        = DATA_POOL_TYPE_INT8,
                .size_bytes       = sizeof(int8_t),
                .ram_size_bytes   = sizeof(ram_i8),
                .protection_class = DATA_POOL_PROT_NONE,
                .persistent       = false,
                .ram_ptr          = ram_i8,
                .default_ptr      = def_i8,
                .bounds = {.has_bounds = true, .min_i64 = -10, .max_i64 = 10},
            },
            {
                .id               = (DataPool_IdType)1,
                .data_type        = DATA_POOL_TYPE_UINT8,
                .size_bytes       = sizeof(uint8_t),
                .ram_size_bytes   = sizeof(ram_u8),
                .protection_class = DATA_POOL_PROT_NONE,
                .persistent       = false,
                .ram_ptr          = ram_u8,
                .default_ptr      = def_u8,
                .bounds = {.has_bounds = true, .min_u64 = 5U, .max_u64 = 200U},
            },
        };
        DataPool_ConfigType cfg = {.descriptors      = descs,
                                   .descriptor_count = 2U};

        int8_t  v_i8 = -10;
        uint8_t v_u8 = 200U;

        TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_Init(&ctx, &cfg));
        TEST_ASSERT_EQUAL_INT(
            DATA_POOL_OK,
            DataPool_Write(&ctx, (DataPool_IdType)0, &v_i8, sizeof(v_i8)));
        v_i8 = -11;
        TEST_ASSERT_EQUAL_INT(
            DATA_POOL_ERR_OUT_OF_RANGE,
            DataPool_Write(&ctx, (DataPool_IdType)0, &v_i8, sizeof(v_i8)));
        v_i8 = 11;
        TEST_ASSERT_EQUAL_INT(
            DATA_POOL_ERR_OUT_OF_RANGE,
            DataPool_Write(&ctx, (DataPool_IdType)0, &v_i8, sizeof(v_i8)));

        TEST_ASSERT_EQUAL_INT(
            DATA_POOL_OK,
            DataPool_Write(&ctx, (DataPool_IdType)1, &v_u8, sizeof(v_u8)));
        v_u8 = 4U;
        TEST_ASSERT_EQUAL_INT(
            DATA_POOL_ERR_OUT_OF_RANGE,
            DataPool_Write(&ctx, (DataPool_IdType)1, &v_u8, sizeof(v_u8)));
        v_u8 = 201U;
        TEST_ASSERT_EQUAL_INT(
            DATA_POOL_ERR_OUT_OF_RANGE,
            DataPool_Write(&ctx, (DataPool_IdType)1, &v_u8, sizeof(v_u8)));
    }

    /* --- INT16 & UINT16 with bounds --- */
    {
        uint8_t               ram_i16[2] = {0U};
        uint8_t               ram_u16[2] = {0U};
        const uint8_t         def_i16[2] = {0U};
        const uint8_t         def_u16[2] = {0U};
        DataPool_ItemDescType descs[2]   = {
            {
                .id               = (DataPool_IdType)0,
                .data_type        = DATA_POOL_TYPE_INT16,
                .size_bytes       = sizeof(int16_t),
                .ram_size_bytes   = sizeof(ram_i16),
                .protection_class = DATA_POOL_PROT_NONE,
                .ram_ptr          = ram_i16,
                .default_ptr      = def_i16,
                .bounds = {.has_bounds = true, .min_i64 = -500, .max_i64 = 500},
            },
            {
                .id               = (DataPool_IdType)1,
                .data_type        = DATA_POOL_TYPE_UINT16,
                .size_bytes       = sizeof(uint16_t),
                .ram_size_bytes   = sizeof(ram_u16),
                .protection_class = DATA_POOL_PROT_NONE,
                .ram_ptr          = ram_u16,
                .default_ptr      = def_u16,
                .bounds           = {.has_bounds = true,
                                     .min_u64    = 100U,
                                     .max_u64    = 5000U},
            },
        };
        DataPool_ConfigType cfg = {.descriptors      = descs,
                                   .descriptor_count = 2U};

        int16_t  v_i16 = -500;
        uint16_t v_u16 = 5000U;

        TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_Init(&ctx, &cfg));
        TEST_ASSERT_EQUAL_INT(
            DATA_POOL_OK,
            DataPool_Write(&ctx, (DataPool_IdType)0, &v_i16, sizeof(v_i16)));
        v_i16 = -501;
        TEST_ASSERT_EQUAL_INT(
            DATA_POOL_ERR_OUT_OF_RANGE,
            DataPool_Write(&ctx, (DataPool_IdType)0, &v_i16, sizeof(v_i16)));

        TEST_ASSERT_EQUAL_INT(
            DATA_POOL_OK,
            DataPool_Write(&ctx, (DataPool_IdType)1, &v_u16, sizeof(v_u16)));
        v_u16 = 99U;
        TEST_ASSERT_EQUAL_INT(
            DATA_POOL_ERR_OUT_OF_RANGE,
            DataPool_Write(&ctx, (DataPool_IdType)1, &v_u16, sizeof(v_u16)));
    }

    /* --- INT32 & UINT32 with bounds --- */
    {
        uint8_t               ram_i32[4] = {0U};
        uint8_t               ram_u32[4] = {0U};
        const uint8_t         def_i32[4] = {0U};
        const uint8_t         def_u32[4] = {0U};
        DataPool_ItemDescType descs[2]   = {
            {
                .id               = (DataPool_IdType)0,
                .data_type        = DATA_POOL_TYPE_INT32,
                .size_bytes       = sizeof(int32_t),
                .ram_size_bytes   = sizeof(ram_i32),
                .protection_class = DATA_POOL_PROT_NONE,
                .ram_ptr          = ram_i32,
                .default_ptr      = def_i32,
                .bounds           = {.has_bounds = true,
                                     .min_i64    = -100000,
                                     .max_i64    = 100000},
            },
            {
                .id               = (DataPool_IdType)1,
                .data_type        = DATA_POOL_TYPE_UINT32,
                .size_bytes       = sizeof(uint32_t),
                .ram_size_bytes   = sizeof(ram_u32),
                .protection_class = DATA_POOL_PROT_NONE,
                .ram_ptr          = ram_u32,
                .default_ptr      = def_u32,
                .bounds           = {.has_bounds = true,
                                     .min_u64    = 10U,
                                     .max_u64    = 1000000U},
            },
        };
        DataPool_ConfigType cfg = {.descriptors      = descs,
                                   .descriptor_count = 2U};

        int32_t  v_i32 = 100000;
        uint32_t v_u32 = 10U;

        TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_Init(&ctx, &cfg));
        TEST_ASSERT_EQUAL_INT(
            DATA_POOL_OK,
            DataPool_Write(&ctx, (DataPool_IdType)0, &v_i32, sizeof(v_i32)));
        v_i32 = 100001;
        TEST_ASSERT_EQUAL_INT(
            DATA_POOL_ERR_OUT_OF_RANGE,
            DataPool_Write(&ctx, (DataPool_IdType)0, &v_i32, sizeof(v_i32)));

        TEST_ASSERT_EQUAL_INT(
            DATA_POOL_OK,
            DataPool_Write(&ctx, (DataPool_IdType)1, &v_u32, sizeof(v_u32)));
        v_u32 = 1000001U;
        TEST_ASSERT_EQUAL_INT(
            DATA_POOL_ERR_OUT_OF_RANGE,
            DataPool_Write(&ctx, (DataPool_IdType)1, &v_u32, sizeof(v_u32)));
    }

    /* --- BOOL & BYTES (unbounded) --- */
    {
        uint8_t               ram_bool[1]   = {0U};
        uint8_t               ram_bytes[16] = {0U}; /* SW_ECC for 8 bytes */
        const uint8_t         def_bool[1]   = {0U};
        const uint8_t         def_bytes[8]  = {1, 2, 3, 4, 5, 6, 7, 8};
        DataPool_ItemDescType descs[2]      = {
            {
                .id               = (DataPool_IdType)0,
                .data_type        = DATA_POOL_TYPE_BOOL,
                .size_bytes       = sizeof(bool),
                .ram_size_bytes   = sizeof(ram_bool),
                .protection_class = DATA_POOL_PROT_NONE,
                .ram_ptr          = ram_bool,
                .default_ptr      = def_bool,
                .bounds           = {.has_bounds = false},
            },
            {
                .id               = (DataPool_IdType)1,
                .data_type        = DATA_POOL_TYPE_BYTES,
                .size_bytes       = 8U,
                .ram_size_bytes   = sizeof(ram_bytes),
                .protection_class = DATA_POOL_PROT_SW_ECC,
                .ram_ptr          = ram_bytes,
                .default_ptr      = def_bytes,
                .bounds           = {.has_bounds = false},
            },
        };
        DataPool_ConfigType cfg = {.descriptors      = descs,
                                   .descriptor_count = 2U};

        bool          b_in     = true;
        bool          b_out    = false;
        const uint8_t blob[8]  = {0xAA, 0xBB, 0xCC, 0xDD,
                                  0x11, 0x22, 0x33, 0x44};
        uint8_t       b_buf[8] = {0U};

        TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_Init(&ctx, &cfg));
        TEST_ASSERT_EQUAL_INT(
            DATA_POOL_OK,
            DataPool_Write(&ctx, (DataPool_IdType)0, &b_in, sizeof(b_in)));
        TEST_ASSERT_EQUAL_INT(
            DATA_POOL_OK,
            DataPool_Read(&ctx, (DataPool_IdType)0, &b_out, sizeof(b_out)));
        TEST_ASSERT_TRUE(b_out);

        TEST_ASSERT_EQUAL_INT(
            DATA_POOL_OK,
            DataPool_Write(&ctx, (DataPool_IdType)1, blob, sizeof(blob)));
        TEST_ASSERT_EQUAL_INT(
            DATA_POOL_OK,
            DataPool_Read(&ctx, (DataPool_IdType)1, b_buf, sizeof(b_buf)));
        TEST_ASSERT_EQUAL_UINT8_ARRAY(blob, b_buf, sizeof(blob));
    }
}

/**
 * @brief In a HW ECC build (DATA_POOL_TARGET_HAS_HW_ECC_RAM=1), the manifest
 *        item Adc0ScalingFactor must be classified DATA_POOL_PROT_HW_ECC and
 *        placed in the .data_pool_hw_ecc section, matching the on-target
 *        configuration. Guarded so the default (SW ECC) build skips it.
 */
void test_dp_hw_ecc_protection_class_when_target_has_hw_ecc(void)
{
#if (DATA_POOL_TARGET_HAS_HW_ECC_RAM != 0)
    const DataPool_ConfigType   *cfg = DataPool_GetDefaultConfig();
    const DataPool_ItemDescType *desc =
        &cfg->descriptors[DATA_POOL_ID_ADC0SCALINGFACTOR];

    TEST_ASSERT_NOT_NULL(cfg);
    TEST_ASSERT_EQUAL_INT(DATA_POOL_PROT_HW_ECC, desc->protection_class);
    /* HW ECC items store the raw payload (no SW ECC parity overhead) */
    TEST_ASSERT_EQUAL_UINT(desc->size_bytes, desc->ram_size_bytes);
    TEST_ASSERT_TRUE(desc->persistent);
#else
    TEST_IGNORE_MESSAGE(
        "Skipped: DATA_POOL_TARGET_HAS_HW_ECC_RAM=0 in this build");
#endif
}

/* ========================================================================== */
/*                 SECTION 2: NEGATIVE TEST CASES                             */
/* ========================================================================== */

/**
 * @brief Every runtime API returns DATA_POOL_ERR_NOT_INIT when called on an
 *        uninitialized context.
 */
void test_dp_neg_uninitialized_context(void)
{
    DataPool_CtxType        ctx;
    uint16_t                val_u16 = 0U;
    DataPool_HealthType     health;
    DataPool_StatsType      stats;
    DataPool_HwEccEventType ev = {
        .source     = DATA_POOL_MEM_RAM,
        .severity   = DATA_POOL_ECC_SINGLE_BIT,
        .fault_addr = 0U,
        .has_addr   = false,
    };

    (void)memset(&ctx, 0, sizeof(ctx));

    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_ERR_NOT_INIT,
        DataPool_Read(&ctx, DATA_POOL_ID_ADC0RAW, &val_u16, sizeof(val_u16)));
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_ERR_NOT_INIT,
        DataPool_Write(&ctx, DATA_POOL_ID_ADC0RAW, &val_u16, sizeof(val_u16)));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_NOT_INIT,
                          DataPool_Save(&ctx, DATA_POOL_ID_ADC0SCALINGFACTOR));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_NOT_INIT, DataPool_SaveAllDirty(&ctx));
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_ERR_NOT_INIT,
        DataPool_ReloadFromNvm(&ctx, DATA_POOL_ID_ADC0SCALINGFACTOR));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_NOT_INIT,
                          DataPool_ResetToDefault(&ctx, DATA_POOL_ID_ADC0RAW));
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_ERR_NOT_INIT,
        DataPool_GetHealth(&ctx, DATA_POOL_ID_ADC0RAW, &health));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_NOT_INIT,
                          DataPool_GetStats(&ctx, &stats));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_NOT_INIT,
                          DataPool_ReportHwEccError(&ctx, &ev));
}

/**
 * @brief NULL pointer arguments across all APIs return
 *        DATA_POOL_ERR_INVALID_ARG.
 */
void test_dp_neg_null_arguments(void)
{
    DataPool_CtxType        ctx;
    uint16_t                val_u16 = 0U;
    DataPool_HealthType     health;
    DataPool_StatsType      stats;
    DataPool_HwEccEventType ev = {0};

    InitDefaultPool(&ctx);

    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_INVALID_ARG,
                          DataPool_Init(NULL, DataPool_GetDefaultConfig()));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_INVALID_ARG, DataPool_Init(&ctx, NULL));

    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_ERR_INVALID_ARG,
        DataPool_Read(NULL, DATA_POOL_ID_ADC0RAW, &val_u16, sizeof(val_u16)));
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_ERR_INVALID_ARG,
        DataPool_Read(&ctx, DATA_POOL_ID_ADC0RAW, NULL, sizeof(val_u16)));

    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_ERR_INVALID_ARG,
        DataPool_Write(NULL, DATA_POOL_ID_ADC0RAW, &val_u16, sizeof(val_u16)));
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_ERR_INVALID_ARG,
        DataPool_Write(&ctx, DATA_POOL_ID_ADC0RAW, NULL, sizeof(val_u16)));

    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_INVALID_ARG,
                          DataPool_Save(NULL, DATA_POOL_ID_ADC0SCALINGFACTOR));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_INVALID_ARG,
                          DataPool_SaveAllDirty(NULL));
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_ERR_INVALID_ARG,
        DataPool_ReloadFromNvm(NULL, DATA_POOL_ID_ADC0SCALINGFACTOR));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_INVALID_ARG,
                          DataPool_ResetToDefault(NULL, DATA_POOL_ID_ADC0RAW));

    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_ERR_INVALID_ARG,
        DataPool_GetHealth(NULL, DATA_POOL_ID_ADC0RAW, &health));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_INVALID_ARG,
                          DataPool_GetHealth(&ctx, DATA_POOL_ID_ADC0RAW, NULL));

    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_INVALID_ARG,
                          DataPool_GetStats(NULL, &stats));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_INVALID_ARG,
                          DataPool_GetStats(&ctx, NULL));

    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_INVALID_ARG,
                          DataPool_ReportHwEccError(NULL, &ev));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_INVALID_ARG,
                          DataPool_ReportHwEccError(&ctx, NULL));
}

/**
 * @brief Invalid configurations passed to DataPool_Init() are rejected.
 */
void test_dp_neg_init_invalid_descriptors(void)
{
    DataPool_CtxType ctx;
    uint8_t          ram[8] = {0U};
    uint8_t          def[4] = {0U};

    DataPool_ItemDescType bad_desc = {
        .id               = (DataPool_IdType)0,
        .data_type        = DATA_POOL_TYPE_UINT32,
        .size_bytes       = 4U,
        .ram_size_bytes   = 4U,
        .protection_class = DATA_POOL_PROT_NONE,
        .persistent       = false,
        .ram_ptr          = ram,
        .default_ptr      = def,
        .bounds           = {.has_bounds = false},
    };
    DataPool_ConfigType cfg;

    /* NULL descriptors */
    cfg.descriptors      = NULL;
    cfg.descriptor_count = 1U;
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_INVALID_ARG, DataPool_Init(&ctx, &cfg));

    /* Zero descriptor_count */
    cfg.descriptors      = &bad_desc;
    cfg.descriptor_count = 0U;
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_INVALID_ARG, DataPool_Init(&ctx, &cfg));

    /* descriptor_count > DATA_POOL_ID_MAX */
    cfg.descriptor_count = (size_t)DATA_POOL_ID_MAX + 1U;
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_INVALID_ARG, DataPool_Init(&ctx, &cfg));

    /* Mismatched id != index */
    cfg.descriptor_count = 1U;
    bad_desc.id          = (DataPool_IdType)1;
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_INVALID_ARG, DataPool_Init(&ctx, &cfg));
    bad_desc.id = (DataPool_IdType)0;

    /* Zero size_bytes */
    bad_desc.size_bytes = 0U;
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_INVALID_ARG, DataPool_Init(&ctx, &cfg));

    /* size_bytes > DATA_POOL_MAX_ITEM_SIZE */
    bad_desc.size_bytes     = DATA_POOL_MAX_ITEM_SIZE + 1U;
    bad_desc.ram_size_bytes = DATA_POOL_MAX_ITEM_SIZE + 1U;
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_INVALID_ARG, DataPool_Init(&ctx, &cfg));
    bad_desc.size_bytes     = 4U;
    bad_desc.ram_size_bytes = 4U;

    /* NULL ram_ptr */
    bad_desc.ram_ptr = NULL;
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_INVALID_ARG, DataPool_Init(&ctx, &cfg));
    bad_desc.ram_ptr = ram;

    /* NULL default_ptr */
    bad_desc.default_ptr = NULL;
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_INVALID_ARG, DataPool_Init(&ctx, &cfg));
    bad_desc.default_ptr = def;

    /* ram_size_bytes too small for PROT_NONE */
    bad_desc.ram_size_bytes = 3U;
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_INVALID_ARG, DataPool_Init(&ctx, &cfg));

    /* ram_size_bytes too small for PROT_SW_ECC (needs 2 * size_bytes = 8) */
    bad_desc.protection_class = DATA_POOL_PROT_SW_ECC;
    bad_desc.ram_size_bytes   = 7U;
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_INVALID_ARG, DataPool_Init(&ctx, &cfg));
}

/**
 * @brief Out-of-range item IDs and mismatched buffer sizes return
 *        DATA_POOL_ERR_INVALID_ARG.
 */
void test_dp_neg_invalid_id_and_buffer_size(void)
{
    DataPool_CtxType    ctx;
    uint32_t            buf    = 0U;
    DataPool_HealthType health = DATA_POOL_HEALTH_OK;
    DataPool_IdType     bad_id = DATA_POOL_ID_MAX;

    InitDefaultPool(&ctx);

    /* Invalid ID == DATA_POOL_ID_MAX */
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_INVALID_ARG,
                          DataPool_Read(&ctx, bad_id, &buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_INVALID_ARG,
                          DataPool_Write(&ctx, bad_id, &buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_INVALID_ARG,
                          DataPool_Save(&ctx, bad_id));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_INVALID_ARG,
                          DataPool_ReloadFromNvm(&ctx, bad_id));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_INVALID_ARG,
                          DataPool_ResetToDefault(&ctx, bad_id));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_INVALID_ARG,
                          DataPool_GetHealth(&ctx, bad_id, &health));

    /* Far out-of-range ID */
    bad_id = (DataPool_IdType)99;
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_INVALID_ARG,
                          DataPool_Read(&ctx, bad_id, &buf, 2U));

    /* Buffer size mismatch on Read & Write (Adc0Raw is 2 bytes) */
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_INVALID_ARG,
                          DataPool_Read(&ctx, DATA_POOL_ID_ADC0RAW, &buf, 0U));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_INVALID_ARG,
                          DataPool_Read(&ctx, DATA_POOL_ID_ADC0RAW, &buf, 1U));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_INVALID_ARG,
                          DataPool_Read(&ctx, DATA_POOL_ID_ADC0RAW, &buf, 4U));

    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_INVALID_ARG,
                          DataPool_Write(&ctx, DATA_POOL_ID_ADC0RAW, &buf, 1U));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_INVALID_ARG,
                          DataPool_Write(&ctx, DATA_POOL_ID_ADC0RAW, &buf, 4U));
}

/**
 * @brief Out-of-range float32 writes (below min, above max, NaN, +Inf, -Inf)
 *        return DATA_POOL_ERR_OUT_OF_RANGE and preserve previous value.
 */
void test_dp_neg_float_bounds_and_non_finite(void)
{
    DataPool_CtxType ctx;
    float            scale    = 0.0F;
    float            nan_val  = NAN;
    float            pos_inf  = INFINITY;
    float            neg_inf  = -INFINITY;
    float            too_low  = 0.0099F;
    float            too_high = 100.01F;
    float            neg_val  = -1.0F;

    InitDefaultPool(&ctx);

    /* Establish a known valid value first */
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_Set_Adc0ScalingFactor(&ctx, 10.0F));

    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_OUT_OF_RANGE,
                          DataPool_Set_Adc0ScalingFactor(&ctx, too_low));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_OUT_OF_RANGE,
                          DataPool_Set_Adc0ScalingFactor(&ctx, too_high));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_OUT_OF_RANGE,
                          DataPool_Set_Adc0ScalingFactor(&ctx, neg_val));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_OUT_OF_RANGE,
                          DataPool_Set_Adc0ScalingFactor(&ctx, nan_val));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_OUT_OF_RANGE,
                          DataPool_Set_Adc0ScalingFactor(&ctx, pos_inf));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_OUT_OF_RANGE,
                          DataPool_Set_Adc0ScalingFactor(&ctx, neg_inf));

    /* Stored value must remain untouched at 10.0f */
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_Get_Adc0ScalingFactor(&ctx, &scale));
    TEST_ASSERT_FLOAT_WITHIN(1e-5F, 10.0F, scale);
}

/**
 * @brief Unsupported type (BYTES) configured with has_bounds=true returns
 *        DATA_POOL_ERR_INVALID_ARG on Write.
 */
void test_dp_neg_bytes_with_bounds_rejected(void)
{
    uint8_t               ram[4] = {0U};
    const uint8_t         def[4] = {0U};
    DataPool_ItemDescType desc   = {
        .id               = (DataPool_IdType)0,
        .data_type        = DATA_POOL_TYPE_BYTES,
        .size_bytes       = 4U,
        .ram_size_bytes   = 4U,
        .protection_class = DATA_POOL_PROT_NONE,
        .ram_ptr          = ram,
        .default_ptr      = def,
        .bounds           = {.has_bounds = true},
    };
    DataPool_ConfigType cfg = {.descriptors = &desc, .descriptor_count = 1U};
    DataPool_CtxType    ctx;
    uint8_t             in[4] = {1U, 2U, 3U, 4U};

    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_Init(&ctx, &cfg));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_INVALID_ARG,
                          DataPool_Write(&ctx, (DataPool_IdType)0, in, 4U));
}

/**
 * @brief Save() and ReloadFromNvm() on a non-persistent item return
 *        DATA_POOL_ERR_NOT_PERSISTENT.
 */
void test_dp_neg_non_persistent_save_and_reload(void)
{
    DataPool_CtxType ctx;

    InitDefaultPool(&ctx);

    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_NOT_PERSISTENT,
                          DataPool_Save(&ctx, DATA_POOL_ID_ADC0RAW));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_NOT_PERSISTENT,
                          DataPool_ReloadFromNvm(&ctx, DATA_POOL_ID_ADC0RAW));
}

/**
 * @brief NVM I/O failures during Save, SaveAllDirty, Init, and ReloadFromNvm
 *        update error statistics, preserve dirty state on failed Save, and
 *        handle corrupt/truncated NVM payloads fail-closed.
 */
void test_dp_neg_nvm_io_and_corruption_failures(void)
{
    DataPool_CtxType           ctx;
    const DataPool_ConfigType *cfg = DataPool_GetDefaultConfig();
    uint32_t nvm_key = cfg->descriptors[DATA_POOL_ID_ADC0SCALINGFACTOR].nvm_key;
    DataPool_StatsType  stats;
    DataPool_HealthType health;
    float               scale = 0.0F;

    InitDefaultPool(&ctx);

    /* 1. Force NVM write failure -> Save returns ERR_NVM_IO, stays dirty */
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_Set_Adc0ScalingFactor(&ctx, 7.5F));
    MockDataPool_SetNvmWriteForceStatus(true, DATA_POOL_ERR_NVM_IO);

    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_NVM_IO,
                          DataPool_Save(&ctx, DATA_POOL_ID_ADC0SCALINGFACTOR));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_GetStats(&ctx, &stats));
    TEST_ASSERT_EQUAL_UINT32(1U, stats.nvm_errors);

    /* Clear failure -> SaveAllDirty retries and succeeds because dirty stayed
     * true */
    MockDataPool_SetNvmWriteForceStatus(false, DATA_POOL_OK);
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_SaveAllDirty(&ctx));

    /* 2. Force NVM read I/O error on ReloadFromNvm -> ERR_CORRUPT + nvm_errors
     */
    MockDataPool_SetNvmReadForceStatus(true, DATA_POOL_ERR_NVM_IO);
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_ERR_CORRUPT,
        DataPool_ReloadFromNvm(&ctx, DATA_POOL_ID_ADC0SCALINGFACTOR));
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_OK,
        DataPool_GetHealth(&ctx, DATA_POOL_ID_ADC0SCALINGFACTOR, &health));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_HEALTH_CORRUPT, health);
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_GetStats(&ctx, &stats));
    TEST_ASSERT_EQUAL_UINT32(2U, stats.nvm_errors);
    MockDataPool_SetNvmReadForceStatus(false, DATA_POOL_OK);

    /* 3. Truncated NVM length on ReloadFromNvm -> ERR_CORRUPT */
    MockDataPool_SetNvmReadTruncateLen(true, 2U);
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_ERR_CORRUPT,
        DataPool_ReloadFromNvm(&ctx, DATA_POOL_ID_ADC0SCALINGFACTOR));
    MockDataPool_SetNvmReadTruncateLen(false, 0U);

    /* 4. Double-bit corrupt NVM payload on boot -> Init succeeds, item CORRUPT,
     *    Read returns ERR_CORRUPT, healthy sibling item still works. */
    TEST_ASSERT_TRUE(MockDataPool_FlipNvmBit(nvm_key, 0U, 0U));
    TEST_ASSERT_TRUE(MockDataPool_FlipNvmBit(nvm_key, 0U, 1U));

    InitDefaultPool(&ctx);
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_OK,
        DataPool_GetHealth(&ctx, DATA_POOL_ID_ADC0SCALINGFACTOR, &health));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_HEALTH_CORRUPT, health);
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_CORRUPT,
                          DataPool_Get_Adc0ScalingFactor(&ctx, &scale));

    /* Sibling item remains fully usable */
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_Set_Adc0Raw(&ctx, 321U));

    /* 5. ReloadFromNvm when NVM slot is blank -> falls back to default (OK) */
    MockDataPool_ClearNvm();
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_OK,
        DataPool_ReloadFromNvm(&ctx, DATA_POOL_ID_ADC0SCALINGFACTOR));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_Get_Adc0ScalingFactor(&ctx, &scale));
    TEST_ASSERT_FLOAT_WITHIN(1e-6F, 1.0F, scale);
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_OK,
        DataPool_GetHealth(&ctx, DATA_POOL_ID_ADC0SCALINGFACTOR, &health));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_HEALTH_DEFAULT, health);
}

/**
 * @brief Mutex lock failures return DATA_POOL_ERR_LOCK_FAILED across all
 *        thread-context APIs (including the 2nd lock inside Save()), while
 *        DataPool_ReportHwEccError() remains lock-free and succeeds.
 */
void test_dp_neg_lock_failures_and_isr_lock_free(void)
{
    DataPool_CtxType        ctx;
    uint16_t                val_u16 = 123U;
    float                   scale   = 2.0F;
    DataPool_HealthType     health;
    DataPool_StatsType      stats;
    DataPool_HwEccEventType ev = {
        .source     = DATA_POOL_MEM_RAM,
        .severity   = DATA_POOL_ECC_SINGLE_BIT,
        .fault_addr = 0U,
        .has_addr   = false,
    };

    /* Lock failure during Init */
    MockDataPool_SetLockShouldFail(true);
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_LOCK_FAILED,
                          DataPool_Init(&ctx, DataPool_GetDefaultConfig()));
    MockDataPool_SetLockShouldFail(false);

    /* Normal Init + dirty persistent item */
    InitDefaultPool(&ctx);
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_Set_Adc0ScalingFactor(&ctx, scale));

    /* Lock failure on all thread-context APIs */
    MockDataPool_SetLockShouldFail(true);

    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_ERR_LOCK_FAILED,
        DataPool_Read(&ctx, DATA_POOL_ID_ADC0RAW, &val_u16, sizeof(val_u16)));
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_ERR_LOCK_FAILED,
        DataPool_Write(&ctx, DATA_POOL_ID_ADC0RAW, &val_u16, sizeof(val_u16)));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_LOCK_FAILED,
                          DataPool_Save(&ctx, DATA_POOL_ID_ADC0SCALINGFACTOR));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_LOCK_FAILED,
                          DataPool_SaveAllDirty(&ctx));
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_ERR_LOCK_FAILED,
        DataPool_ReloadFromNvm(&ctx, DATA_POOL_ID_ADC0SCALINGFACTOR));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_LOCK_FAILED,
                          DataPool_ResetToDefault(&ctx, DATA_POOL_ID_ADC0RAW));
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_ERR_LOCK_FAILED,
        DataPool_GetHealth(&ctx, DATA_POOL_ID_ADC0RAW, &health));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_LOCK_FAILED,
                          DataPool_GetStats(&ctx, &stats));

    /* ISR-safe ReportHwEccError MUST succeed without calling PlatformLock */
    uint32_t locks_before = MockDataPool_GetLockCount();
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_ReportHwEccError(&ctx, &ev));
    TEST_ASSERT_EQUAL_UINT32(locks_before, MockDataPool_GetLockCount());

    /* Fail only on the 2nd lock inside DataPool_Save() (post-NVM-write lock) */
    MockDataPool_SetLockFailOnCall(2U);
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_LOCK_FAILED,
                          DataPool_Save(&ctx, DATA_POOL_ID_ADC0SCALINGFACTOR));

    MockDataPool_SetLockShouldFail(false);
}

/**
 * @brief ReportHwEccError() with has_addr=true returns
 * DATA_POOL_ERR_NOT_IN_POOL when the address lies outside every pool item of
 * the relevant memory type (RAM buffers for MEM_RAM, NVM key ranges for
 * MEM_NVM).
 */
void test_dp_neg_hw_ecc_address_not_in_pool(void)
{
    DataPool_CtxType        ctx;
    uint32_t                unrelated_var = 0UL;
    DataPool_HwEccEventType ev;

    InitDefaultPool(&ctx);

    /* Address on stack, outside Data Pool static RAM buffers */
    ev.source     = DATA_POOL_MEM_RAM;
    ev.severity   = DATA_POOL_ECC_DOUBLE_BIT;
    ev.fault_addr = (uintptr_t)&unrelated_var;
    ev.has_addr   = true;

    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_NOT_IN_POOL,
                          DataPool_ReportHwEccError(&ctx, &ev));

    /* NVM source with has_addr=true is not matched against RAM addresses */
    ev.source     = DATA_POOL_MEM_NVM;
    ev.severity   = DATA_POOL_ECC_DOUBLE_BIT;
    ev.fault_addr = (uintptr_t)DataPool_GetDefaultConfig()
                        ->descriptors[DATA_POOL_ID_ADC0SCALINGFACTOR]
                        .ram_ptr;
    ev.has_addr   = true;

    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_NOT_IN_POOL,
                          DataPool_ReportHwEccError(&ctx, &ev));

    /* NVM source with an unknown NVM key is also NOT_IN_POOL */
    ev.fault_addr = 0xFFFFFFFEU;
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_NOT_IN_POOL,
                          DataPool_ReportHwEccError(&ctx, &ev));
}

/**
 * @brief ReportHwEccError() with source=MEM_NVM and has_addr=true matches the
 * fault address against persistent items' NVM key ranges: a double-bit error
 * at a valid key marks that item CORRUPT, a single-bit error is counted.
 */
void test_dp_hw_ecc_nvm_addressed_events(void)
{
    DataPool_CtxType        ctx;
    DataPool_HwEccEventType ev;
    DataPool_HealthType     health;
    DataPool_StatsType      stats;
    DataPool_FaultEventType fault;
    uint32_t                key;

    InitDefaultPool(&ctx);

    key = DataPool_GetDefaultConfig()
              ->descriptors[DATA_POOL_ID_ADC0SCALINGFACTOR]
              .nvm_key;

    /* Single-bit NVM ECC error at the item's NVM key range -> OK, counted */
    ev.source     = DATA_POOL_MEM_NVM;
    ev.severity   = DATA_POOL_ECC_SINGLE_BIT;
    ev.fault_addr = (uintptr_t)key;
    ev.has_addr   = true;

    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_ReportHwEccError(&ctx, &ev));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_GetStats(&ctx, &stats));
    TEST_ASSERT_EQUAL_UINT32(1U, stats.hw_ecc_single_bit);
    TEST_ASSERT_EQUAL_UINT32(0U, stats.hw_ecc_double_bit);
    TEST_ASSERT_TRUE(MockDataPool_GetFaultAt(0U, &fault));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ID_ADC0SCALINGFACTOR, fault.id);
    TEST_ASSERT_EQUAL_INT(DATA_POOL_MEM_NVM, fault.source);
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK_CORRECTED, fault.status);

    /* Double-bit NVM ECC error inside the key range -> item CORRUPT */
    MockDataPool_ClearFaults();
    ev.severity   = DATA_POOL_ECC_DOUBLE_BIT;
    ev.fault_addr = (uintptr_t)(key + 1U);

    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_ReportHwEccError(&ctx, &ev));
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_OK,
        DataPool_GetHealth(&ctx, DATA_POOL_ID_ADC0SCALINGFACTOR, &health));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_HEALTH_CORRUPT, health);
    TEST_ASSERT_TRUE(MockDataPool_GetFaultAt(0U, &fault));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ID_ADC0SCALINGFACTOR, fault.id);
    TEST_ASSERT_EQUAL_INT(DATA_POOL_MEM_NVM, fault.source);
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ECC_DOUBLE_BIT, fault.severity);
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_CORRUPT, fault.status);

    /* A non-persistent item's RAM address is not matched for MEM_NVM */
    MockDataPool_ClearFaults();
    ev.fault_addr = (uintptr_t)DataPool_GetDefaultConfig()
                        ->descriptors[DATA_POOL_ID_ADC0RAW]
                        .ram_ptr;
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_NOT_IN_POOL,
                          DataPool_ReportHwEccError(&ctx, &ev));
}

/**
 * @brief SaveAllDirty() with 2 persistent items propagates first NVM write
 *        error while still persisting the other healthy dirty item.
 */
void test_dp_neg_save_all_dirty_partial_failure(void)
{
    uint8_t               ram0[8]  = {0U};
    uint8_t               ram1[8]  = {0U};
    const uint8_t         def0[4]  = {0U};
    const uint8_t         def1[4]  = {0U};
    DataPool_ItemDescType descs[2] = {
        {
            .id               = (DataPool_IdType)0,
            .data_type        = DATA_POOL_TYPE_UINT32,
            .size_bytes       = 4U,
            .ram_size_bytes   = sizeof(ram0),
            .protection_class = DATA_POOL_PROT_SW_ECC,
            .persistent       = true,
            .nvm_key          = 301U,
            .ram_ptr          = ram0,
            .default_ptr      = def0,
            .bounds           = {.has_bounds = false},
        },
        {
            .id               = (DataPool_IdType)1,
            .data_type        = DATA_POOL_TYPE_UINT32,
            .size_bytes       = 4U,
            .ram_size_bytes   = sizeof(ram1),
            .protection_class = DATA_POOL_PROT_SW_ECC,
            .persistent       = true,
            .nvm_key          = 302U,
            .ram_ptr          = ram1,
            .default_ptr      = def1,
            .bounds           = {.has_bounds = false},
        },
    };
    DataPool_ConfigType cfg = {.descriptors = descs, .descriptor_count = 2U};
    DataPool_CtxType    ctx;
    uint32_t            v0 = 0x11111111UL;
    uint32_t            v1 = 0x22222222UL;

    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_Init(&ctx, &cfg));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_Write(&ctx, (DataPool_IdType)0,
                                                       &v0, sizeof(v0)));
    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, DataPool_Write(&ctx, (DataPool_IdType)1,
                                                       &v1, sizeof(v1)));

    /* Fail NVM write only for key 301 (item 0); key 302 (item 1) should still
     * save */
    MockDataPool_SetNvmWriteFailOnKey(true, 301U);
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_NVM_IO, DataPool_SaveAllDirty(&ctx));

    /* Item 1 must be present in NVM, item 0 must not */
    TEST_ASSERT_NULL(MockDataPool_GetNvmRawBuffer(301U, NULL));
    TEST_ASSERT_NOT_NULL(MockDataPool_GetNvmRawBuffer(302U, NULL));
}
