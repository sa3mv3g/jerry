/**
 * @file test_data_pool_runner.c
 * @brief Unity test runner for Central Data Pool unit tests.
 *
 * @copyright Copyright (c) 2026
 */

#include <stdio.h>

#include "test_data_pool_mocks.h"
#include "unity.h"

/* ========================================================================== */
/*                 External Test Function Declarations                        */
/* ========================================================================== */

/* Software ECC (Hamming(8,4) SECDED) Tests */
extern void test_ecc_roundtrip_all_byte_values(void);
extern void test_ecc_roundtrip_multibyte_null_optional_outs(void);
extern void test_ecc_zero_length_roundtrip(void);
extern void test_ecc_single_bit_correction_exhaustive(void);
extern void test_ecc_multiple_nibbles_single_bit_correction(void);
extern void test_ecc_double_bit_detection_exhaustive(void);
extern void test_ecc_mixed_single_and_double_bit_errors(void);
extern void test_ecc_encode_invalid_args(void);
extern void test_ecc_decode_invalid_args(void);

/* Data Pool Usage-Based Tests */
extern void test_dp_usage_cold_boot_defaults(void);
extern void test_dp_usage_read_write_and_typed_helpers(void);
extern void test_dp_usage_persistence_and_reboot_restore(void);
extern void test_dp_usage_save_all_dirty_tracking(void);
extern void test_dp_usage_reload_from_nvm_discards_unsaved_ram(void);
extern void test_dp_usage_reset_to_default(void);
extern void test_dp_usage_sw_ecc_single_bit_ram_autoscrub(void);
extern void test_dp_usage_sw_ecc_double_bit_fail_closed_and_recovery(void);
extern void test_dp_usage_nvm_single_bit_boot_and_scrub(void);
extern void test_dp_usage_save_corrects_single_bit_ram_error(void);
extern void test_dp_usage_hw_ecc_ramcfg_isr_simulation(void);
extern void test_dp_usage_all_data_types_and_bounds(void);
extern void test_dp_hw_ecc_protection_class_when_target_has_hw_ecc(void);
extern void test_dp_hw_ecc_nvm_addressed_events(void);

/* Data Pool Negative Tests */
extern void test_dp_neg_uninitialized_context(void);
extern void test_dp_neg_null_arguments(void);
extern void test_dp_neg_init_invalid_descriptors(void);
extern void test_dp_neg_invalid_id_and_buffer_size(void);
extern void test_dp_neg_float_bounds_and_non_finite(void);
extern void test_dp_neg_bytes_with_bounds_rejected(void);
extern void test_dp_neg_non_persistent_save_and_reload(void);
extern void test_dp_neg_nvm_io_and_corruption_failures(void);
extern void test_dp_neg_lock_failures_and_isr_lock_free(void);
extern void test_dp_neg_hw_ecc_address_not_in_pool(void);
extern void test_dp_neg_save_all_dirty_partial_failure(void);

/* ========================================================================== */
/*                 Unity Setup and Teardown                                   */
/* ========================================================================== */

void setUp(void) { MockDataPool_Reset(); }

void tearDown(void)
{
    /* Verify every acquired lock was released cleanly */
    TEST_ASSERT_EQUAL_INT32(0, MockDataPool_GetLockDepth());
}

/* ========================================================================== */
/*                 Main Test Runner                                           */
/* ========================================================================== */

int main(void)
{
    UNITY_BEGIN();

    printf("\n=== Data Pool ECC (Hamming 8,4 SECDED) Tests ===\n");
    RUN_TEST(test_ecc_roundtrip_all_byte_values);
    RUN_TEST(test_ecc_roundtrip_multibyte_null_optional_outs);
    RUN_TEST(test_ecc_zero_length_roundtrip);
    RUN_TEST(test_ecc_single_bit_correction_exhaustive);
    RUN_TEST(test_ecc_multiple_nibbles_single_bit_correction);
    RUN_TEST(test_ecc_double_bit_detection_exhaustive);
    RUN_TEST(test_ecc_mixed_single_and_double_bit_errors);
    RUN_TEST(test_ecc_encode_invalid_args);
    RUN_TEST(test_ecc_decode_invalid_args);

    printf("\n=== Data Pool Usage-Based Tests ===\n");
    RUN_TEST(test_dp_usage_cold_boot_defaults);
    RUN_TEST(test_dp_usage_read_write_and_typed_helpers);
    RUN_TEST(test_dp_usage_persistence_and_reboot_restore);
    RUN_TEST(test_dp_usage_save_all_dirty_tracking);
    RUN_TEST(test_dp_usage_reload_from_nvm_discards_unsaved_ram);
    RUN_TEST(test_dp_usage_reset_to_default);
    RUN_TEST(test_dp_usage_sw_ecc_single_bit_ram_autoscrub);
    RUN_TEST(test_dp_usage_sw_ecc_double_bit_fail_closed_and_recovery);
    RUN_TEST(test_dp_usage_nvm_single_bit_boot_and_scrub);
    RUN_TEST(test_dp_usage_save_corrects_single_bit_ram_error);
    RUN_TEST(test_dp_usage_hw_ecc_ramcfg_isr_simulation);
    RUN_TEST(test_dp_usage_all_data_types_and_bounds);
    RUN_TEST(test_dp_hw_ecc_protection_class_when_target_has_hw_ecc);
    RUN_TEST(test_dp_hw_ecc_nvm_addressed_events);

    printf("\n=== Data Pool Negative Tests ===\n");
    RUN_TEST(test_dp_neg_uninitialized_context);
    RUN_TEST(test_dp_neg_null_arguments);
    RUN_TEST(test_dp_neg_init_invalid_descriptors);
    RUN_TEST(test_dp_neg_invalid_id_and_buffer_size);
    RUN_TEST(test_dp_neg_float_bounds_and_non_finite);
    RUN_TEST(test_dp_neg_bytes_with_bounds_rejected);
    RUN_TEST(test_dp_neg_non_persistent_save_and_reload);
    RUN_TEST(test_dp_neg_nvm_io_and_corruption_failures);
    RUN_TEST(test_dp_neg_lock_failures_and_isr_lock_free);
    RUN_TEST(test_dp_neg_hw_ecc_address_not_in_pool);
    RUN_TEST(test_dp_neg_save_all_dirty_partial_failure);

    return UNITY_END();
}
