/**
 * @file test_runner.c
 * @brief Unity test runner for Modbus library unit tests
 *
 * This file runs all unit tests for the Modbus library modules.
 *
 * @copyright Copyright (c) 2026
 */

#include "unity.h"

/* ==========================================================================
 * External Test Function Declarations
 * ========================================================================== */

/* CRC-16 Tests */
extern void test_crc16_empty_data(void);
extern void test_crc16_single_byte(void);
extern void test_crc16_known_vector_modbus(void);
extern void test_crc16_known_vector_ascii(void);
extern void test_crc16_known_answer_vectors(void);
extern void test_crc16_verify_valid(void);
extern void test_crc16_verify_invalid(void);
extern void test_crc16_null_pointer(void);
extern void test_crc16_large_buffer(void);
extern void test_crc16_write_single_coil(void);
extern void test_crc16_write_multiple_registers(void);
extern void test_crc16_consistency(void);
extern void test_crc16_response_frame(void);
extern void test_crc16_exception_frame(void);
extern void test_crc16_verify_minimum_frame(void);
extern void test_crc16_verify_frame_too_short(void);

/* LRC Tests */
extern void test_lrc_empty_data(void);
extern void test_lrc_single_byte(void);
extern void test_lrc_known_vector(void);
extern void test_lrc_verify_valid(void);
extern void test_lrc_verify_invalid(void);
extern void test_byte_to_ascii(void);
extern void test_ascii_to_byte_valid(void);
extern void test_ascii_to_byte_invalid(void);
extern void test_binary_to_ascii(void);
extern void test_ascii_to_binary(void);
extern void test_binary_to_ascii_buffer_small(void);
extern void test_ascii_to_binary_odd_length(void);
extern void test_lrc_write_single_coil(void);
extern void test_lrc_all_zeros(void);
extern void test_lrc_all_ff(void);
extern void test_conversion_round_trip(void);
extern void test_lrc_null_pointer(void);
extern void test_lrc_verify_null_pointer(void);
extern void test_lrc_verify_minimum_length(void);

/* PDU Tests */
extern void test_pdu_read_coils_request(void);
extern void test_pdu_read_coils_response(void);
extern void test_pdu_read_discrete_inputs_request(void);
extern void test_pdu_read_holding_regs_request(void);
extern void test_pdu_read_holding_regs_response(void);
extern void test_pdu_read_input_regs_request(void);
extern void test_pdu_write_single_coil_on(void);
extern void test_pdu_write_single_coil_off(void);
extern void test_pdu_write_single_reg_request(void);
extern void test_pdu_write_multi_coils_request(void);
extern void test_pdu_write_multi_regs_request(void);
extern void test_pdu_exception_response(void);
extern void test_pdu_serialize_deserialize(void);
extern void test_pdu_serialize_null_pdu(void);
extern void test_pdu_serialize_null_buffer(void);
extern void test_pdu_serialize_buffer_small(void);
extern void test_pdu_deserialize_null_pdu(void);
extern void test_pdu_deserialize_empty(void);

/* RTU Tests */
extern void test_rtu_build_frame_fc03(void);
extern void test_rtu_parse_frame_fc03(void);
extern void test_rtu_parse_frame_invalid_crc(void);
extern void test_rtu_parse_frame_too_short(void);
extern void test_rtu_interframe_delay_9600(void);
extern void test_rtu_interframe_delay_19200(void);
extern void test_rtu_interframe_delay_38400(void);
extern void test_rtu_interchar_timeout_9600(void);
extern void test_rtu_interframe_delay_zero(void);
extern void test_rtu_address_match_direct(void);
extern void test_rtu_address_match_broadcast(void);
extern void test_rtu_address_mismatch(void);
extern void test_rtu_is_broadcast(void);
extern void test_rtu_build_frame_null_adu(void);
extern void test_rtu_build_frame_null_buffer(void);
extern void test_rtu_build_frame_buffer_small(void);
extern void test_rtu_parse_frame_null_frame(void);
extern void test_rtu_parse_frame_null_adu(void);

/* ASCII Tests */
extern void test_ascii_build_frame_fc03(void);
extern void test_ascii_parse_frame_fc03(void);
extern void test_ascii_parse_frame_invalid_lrc(void);
extern void test_ascii_parse_frame_no_start(void);
extern void test_ascii_parse_frame_no_crlf(void);
extern void test_ascii_address_match(void);
extern void test_ascii_is_broadcast(void);
extern void test_ascii_build_frame_null_adu(void);
extern void test_ascii_build_frame_null_buffer(void);
extern void test_ascii_parse_frame_null_frame(void);
extern void test_ascii_parse_frame_null_adu(void);
extern void test_ascii_parse_frame_too_short(void);
extern void test_ascii_frame_round_trip(void);

/* TCP Tests */
extern void test_tcp_build_frame_fc03(void);
extern void test_tcp_parse_frame_fc03(void);
extern void test_tcp_parse_frame_wrong_protocol(void);
extern void test_tcp_parse_frame_length_mismatch(void);
extern void test_tcp_parse_frame_too_short(void);
extern void test_tcp_transaction_id(void);
extern void test_tcp_build_frame_null_adu(void);
extern void test_tcp_build_frame_null_buffer(void);
extern void test_tcp_build_frame_buffer_small(void);
extern void test_tcp_parse_frame_null_frame(void);
extern void test_tcp_parse_frame_null_adu(void);
extern void test_tcp_frame_round_trip(void);
extern void test_tcp_parse_response_frame(void);
extern void test_tcp_parse_exception_frame(void);

/* Core Tests (modbus_core.c FC dispatch + quantity validation) */
extern void test_core_init_deinit(void);
extern void test_core_process_null_params(void);
extern void test_core_process_not_initialized(void);
extern void test_core_fc01_valid(void);
extern void test_core_fc01_quantity_zero(void);
extern void test_core_fc01_quantity_too_large(void);
extern void test_core_fc03_valid(void);
extern void test_core_fc03_quantity_zero(void);
extern void test_core_fc03_quantity_too_large(void);
extern void test_core_fc05_valid(void);
extern void test_core_fc15_valid(void);
extern void test_core_fc15_quantity_zero(void);
extern void test_core_fc15_quantity_too_large(void);
extern void test_core_fc16_valid(void);
extern void test_core_fc16_quantity_zero(void);
extern void test_core_fc16_quantity_too_large(void);
extern void test_core_unsupported_fc(void);

/* ==========================================================================
 * Unity Setup and Teardown
 * ========================================================================== */

void setUp(void)
{
    /* Called before each test */
}

void tearDown(void)
{
    /* Called after each test */
}

/* ==========================================================================
 * Main Test Runner
 * ========================================================================== */

int main(void)
{
    UNITY_BEGIN();

    /* ======================================================================
     * CRC-16 Module Tests
     * ====================================================================== */
    printf("\n=== CRC-16 Module Tests ===\n");
    RUN_TEST(test_crc16_empty_data);
    RUN_TEST(test_crc16_single_byte);
    RUN_TEST(test_crc16_known_vector_modbus);
    RUN_TEST(test_crc16_known_vector_ascii);
    RUN_TEST(test_crc16_known_answer_vectors);
    RUN_TEST(test_crc16_verify_valid);
    RUN_TEST(test_crc16_verify_invalid);
    RUN_TEST(test_crc16_null_pointer);
    RUN_TEST(test_crc16_large_buffer);
    RUN_TEST(test_crc16_write_single_coil);
    RUN_TEST(test_crc16_write_multiple_registers);
    RUN_TEST(test_crc16_consistency);
    RUN_TEST(test_crc16_response_frame);
    RUN_TEST(test_crc16_exception_frame);
    RUN_TEST(test_crc16_verify_minimum_frame);
    RUN_TEST(test_crc16_verify_frame_too_short);

    /* ======================================================================
     * LRC Module Tests
     * ====================================================================== */
    printf("\n=== LRC Module Tests ===\n");
    RUN_TEST(test_lrc_empty_data);
    RUN_TEST(test_lrc_single_byte);
    RUN_TEST(test_lrc_known_vector);
    RUN_TEST(test_lrc_verify_valid);
    RUN_TEST(test_lrc_verify_invalid);
    RUN_TEST(test_byte_to_ascii);
    RUN_TEST(test_ascii_to_byte_valid);
    RUN_TEST(test_ascii_to_byte_invalid);
    RUN_TEST(test_binary_to_ascii);
    RUN_TEST(test_ascii_to_binary);
    RUN_TEST(test_binary_to_ascii_buffer_small);
    RUN_TEST(test_ascii_to_binary_odd_length);
    RUN_TEST(test_lrc_write_single_coil);
    RUN_TEST(test_lrc_all_zeros);
    RUN_TEST(test_lrc_all_ff);
    RUN_TEST(test_conversion_round_trip);
    RUN_TEST(test_lrc_null_pointer);
    RUN_TEST(test_lrc_verify_null_pointer);
    RUN_TEST(test_lrc_verify_minimum_length);

    /* ======================================================================
     * PDU Module Tests
     * ====================================================================== */
    printf("\n=== PDU Module Tests ===\n");
    RUN_TEST(test_pdu_read_coils_request);
    RUN_TEST(test_pdu_read_coils_response);
    RUN_TEST(test_pdu_read_discrete_inputs_request);
    RUN_TEST(test_pdu_read_holding_regs_request);
    RUN_TEST(test_pdu_read_holding_regs_response);
    RUN_TEST(test_pdu_read_input_regs_request);
    RUN_TEST(test_pdu_write_single_coil_on);
    RUN_TEST(test_pdu_write_single_coil_off);
    RUN_TEST(test_pdu_write_single_reg_request);
    RUN_TEST(test_pdu_write_multi_coils_request);
    RUN_TEST(test_pdu_write_multi_regs_request);
    RUN_TEST(test_pdu_exception_response);
    RUN_TEST(test_pdu_serialize_deserialize);
    RUN_TEST(test_pdu_serialize_null_pdu);
    RUN_TEST(test_pdu_serialize_null_buffer);
    RUN_TEST(test_pdu_serialize_buffer_small);
    RUN_TEST(test_pdu_deserialize_null_pdu);
    RUN_TEST(test_pdu_deserialize_empty);

    /* ======================================================================
     * RTU Module Tests
     * ====================================================================== */
    printf("\n=== RTU Module Tests ===\n");
    RUN_TEST(test_rtu_build_frame_fc03);
    RUN_TEST(test_rtu_parse_frame_fc03);
    RUN_TEST(test_rtu_parse_frame_invalid_crc);
    RUN_TEST(test_rtu_parse_frame_too_short);
    RUN_TEST(test_rtu_interframe_delay_9600);
    RUN_TEST(test_rtu_interframe_delay_19200);
    RUN_TEST(test_rtu_interframe_delay_38400);
    RUN_TEST(test_rtu_interchar_timeout_9600);
    RUN_TEST(test_rtu_interframe_delay_zero);
    RUN_TEST(test_rtu_address_match_direct);
    RUN_TEST(test_rtu_address_match_broadcast);
    RUN_TEST(test_rtu_address_mismatch);
    RUN_TEST(test_rtu_is_broadcast);
    RUN_TEST(test_rtu_build_frame_null_adu);
    RUN_TEST(test_rtu_build_frame_null_buffer);
    RUN_TEST(test_rtu_build_frame_buffer_small);
    RUN_TEST(test_rtu_parse_frame_null_frame);
    RUN_TEST(test_rtu_parse_frame_null_adu);

    /* ======================================================================
     * ASCII Module Tests
     * ====================================================================== */
    printf("\n=== ASCII Module Tests ===\n");
    RUN_TEST(test_ascii_build_frame_fc03);
    RUN_TEST(test_ascii_parse_frame_fc03);
    RUN_TEST(test_ascii_parse_frame_invalid_lrc);
    RUN_TEST(test_ascii_parse_frame_no_start);
    RUN_TEST(test_ascii_parse_frame_no_crlf);
    RUN_TEST(test_ascii_address_match);
    RUN_TEST(test_ascii_is_broadcast);
    RUN_TEST(test_ascii_build_frame_null_adu);
    RUN_TEST(test_ascii_build_frame_null_buffer);
    RUN_TEST(test_ascii_parse_frame_null_frame);
    RUN_TEST(test_ascii_parse_frame_null_adu);
    RUN_TEST(test_ascii_parse_frame_too_short);
    RUN_TEST(test_ascii_frame_round_trip);

    /* ======================================================================
     * TCP Module Tests
     * ====================================================================== */
    printf("\n=== TCP Module Tests ===\n");
    RUN_TEST(test_tcp_build_frame_fc03);
    RUN_TEST(test_tcp_parse_frame_fc03);
    RUN_TEST(test_tcp_parse_frame_wrong_protocol);
    RUN_TEST(test_tcp_parse_frame_length_mismatch);
    RUN_TEST(test_tcp_parse_frame_too_short);
    RUN_TEST(test_tcp_transaction_id);
    RUN_TEST(test_tcp_build_frame_null_adu);
    RUN_TEST(test_tcp_build_frame_null_buffer);
    RUN_TEST(test_tcp_build_frame_buffer_small);
    RUN_TEST(test_tcp_parse_frame_null_frame);
    RUN_TEST(test_tcp_parse_frame_null_adu);
    RUN_TEST(test_tcp_frame_round_trip);
    RUN_TEST(test_tcp_parse_response_frame);
    RUN_TEST(test_tcp_parse_exception_frame);

    /* ======================================================================
     * Core Module Tests (FC dispatch + quantity validation)
     * ====================================================================== */
    printf("\n=== Core Module Tests ===\n");
    RUN_TEST(test_core_init_deinit);
    RUN_TEST(test_core_process_null_params);
    RUN_TEST(test_core_process_not_initialized);
    RUN_TEST(test_core_fc01_valid);
    RUN_TEST(test_core_fc01_quantity_zero);
    RUN_TEST(test_core_fc01_quantity_too_large);
    RUN_TEST(test_core_fc03_valid);
    RUN_TEST(test_core_fc03_quantity_zero);
    RUN_TEST(test_core_fc03_quantity_too_large);
    RUN_TEST(test_core_fc05_valid);
    RUN_TEST(test_core_fc15_valid);
    RUN_TEST(test_core_fc15_quantity_zero);
    RUN_TEST(test_core_fc15_quantity_too_large);
    RUN_TEST(test_core_fc16_valid);
    RUN_TEST(test_core_fc16_quantity_zero);
    RUN_TEST(test_core_fc16_quantity_too_large);
    RUN_TEST(test_core_unsupported_fc);

    return UNITY_END();
}
