/**
 * @file test_modbus_core.c
 * @brief Unity unit tests for Modbus core request dispatch (modbus_core.c)
 *
 * Exercises modbus_slave_process_pdu() for FC01/FC03/FC05/FC15/FC16 using
 * the stub callbacks from test_modbus_callbacks.c, asserting quantity
 * validation (0 -> exception 0x03, >max -> exception 0x03) and correct
 * response PDU contents for valid requests.
 *
 * @copyright Copyright (c) 2026
 */

#include "unity.h"
#include "modbus.h"
#include "modbus_internal.h"
#include "modbus_types.h"
#include <string.h>

/* ==========================================================================
 * Local Helpers
 * ========================================================================== */

static modbus_context_t s_ctx;

static void core_setup(void)
{
    modbus_config_t config;

    (void)memset(&config, 0, sizeof(config));
    config.mode                 = MODBUS_MODE_SLAVE;
    config.protocol             = MODBUS_PROTOCOL_RTU;
    config.unit_id              = 1U;
    config.response_timeout_ms  = 1000U;
    config.inter_frame_delay_us = 1750U;
    config.transport.serial.baudrate = 19200U;
    config.transport.serial.data_bits = 8U;
    config.transport.serial.stop_bits = 1U;
    config.transport.serial.parity    = MODBUS_PARITY_NONE;

    TEST_ASSERT_EQUAL(MODBUS_OK, modbus_init(&s_ctx, &config));
}

/**
 * @brief Build a request PDU by hand (FC + raw data bytes, big-endian fields)
 */
static void make_request(modbus_pdu_t* pdu, uint8_t fc, const uint8_t* data,
                         uint16_t len)
{
    pdu->function_code = fc;
    if ((data != NULL) && (len > 0U))
    {
        (void)memcpy(pdu->data, data, len);
    }
    pdu->data_length = len;
}

/**
 * @brief Build a read-bits (FC01/FC02) or read-registers (FC03/FC04) request
 */
static void make_read_request(modbus_pdu_t* pdu, uint8_t fc,
                              uint16_t start_address, uint16_t quantity)
{
    pdu->function_code = fc;
    pdu->data[0]       = (uint8_t)(start_address >> 8U);
    pdu->data[1]       = (uint8_t)(start_address & 0xFFU);
    pdu->data[2]       = (uint8_t)(quantity >> 8U);
    pdu->data[3]       = (uint8_t)(quantity & 0xFFU);
    pdu->data_length   = 4U;
}

/**
 * @brief Build a write-multiple-coils (FC15) request
 */
static void make_write_multi_coils_request(modbus_pdu_t* pdu,
                                           uint16_t start_address,
                                           uint16_t quantity,
                                           const uint8_t* values,
                                           uint8_t byte_count)
{
    pdu->function_code = MODBUS_FC_WRITE_MULTIPLE_COILS;
    pdu->data[0]       = (uint8_t)(start_address >> 8U);
    pdu->data[1]       = (uint8_t)(start_address & 0xFFU);
    pdu->data[2]       = (uint8_t)(quantity >> 8U);
    pdu->data[3]       = (uint8_t)(quantity & 0xFFU);
    pdu->data[4]       = byte_count;
    if ((values != NULL) && (byte_count > 0U))
    {
        (void)memcpy(&pdu->data[5], values, byte_count);
    }
    pdu->data_length = (uint16_t)(5U + byte_count);
}

/**
 * @brief Build a write-multiple-registers (FC16) request
 */
static void make_write_multi_regs_request(modbus_pdu_t* pdu,
                                          uint16_t start_address,
                                          uint16_t quantity,
                                          const uint16_t* values)
{
    uint8_t byte_count = (uint8_t)(quantity * 2U);
    uint16_t i;

    pdu->function_code = MODBUS_FC_WRITE_MULTIPLE_REGISTERS;
    pdu->data[0]       = (uint8_t)(start_address >> 8U);
    pdu->data[1]       = (uint8_t)(start_address & 0xFFU);
    pdu->data[2]       = (uint8_t)(quantity >> 8U);
    pdu->data[3]       = (uint8_t)(quantity & 0xFFU);
    pdu->data[4]       = byte_count;
    for (i = 0U; i < quantity; i++)
    {
        uint16_t v = values[i];
        pdu->data[5U + (i * 2U)]       = (uint8_t)(v >> 8U);
        pdu->data[6U + (i * 2U)]       = (uint8_t)(v & 0xFFU);
    }
    pdu->data_length = (uint16_t)(5U + byte_count);
}

/**
 * @brief Assert the response is an exception with the expected code
 */
static void assert_exception(const modbus_pdu_t* response, uint8_t fc,
                             modbus_exception_t expected)
{
    modbus_exception_t exc = MODBUS_EXCEPTION_NONE;

    TEST_ASSERT_TRUE(modbus_pdu_is_exception(response));
    TEST_ASSERT_EQUAL_HEX8((uint8_t)(fc | 0x80U), response->function_code);
    TEST_ASSERT_EQUAL(MODBUS_OK, modbus_pdu_get_exception(response, &exc));
    TEST_ASSERT_EQUAL_HEX8((uint8_t)expected, (uint8_t)exc);
}

/* ==========================================================================
 * Test Cases - Context Management
 * ========================================================================== */

void test_core_init_deinit(void)
{
    modbus_context_t   ctx;
    modbus_config_t    config;

    (void)memset(&config, 0, sizeof(config));
    config.mode     = MODBUS_MODE_SLAVE;
    config.protocol = MODBUS_PROTOCOL_RTU;
    config.unit_id  = 1U;

    TEST_ASSERT_EQUAL(MODBUS_OK, modbus_init(&ctx, &config));
    TEST_ASSERT_EQUAL(MODBUS_STATE_IDLE, modbus_get_state(&ctx));
    TEST_ASSERT_EQUAL(MODBUS_OK, modbus_deinit(&ctx));
    TEST_ASSERT_EQUAL(MODBUS_ERROR_NOT_INITIALIZED, modbus_deinit(&ctx));

    TEST_ASSERT_EQUAL(MODBUS_ERROR_INVALID_PARAM, modbus_init(NULL, &config));
    TEST_ASSERT_EQUAL(MODBUS_ERROR_INVALID_PARAM, modbus_init(&ctx, NULL));
}

void test_core_process_null_params(void)
{
    modbus_pdu_t request;
    modbus_pdu_t response;
    uint8_t      data[4] = {0x00, 0x00, 0x00, 0x01};

    core_setup();
    make_request(&request, MODBUS_FC_READ_HOLDING_REGISTERS, data, sizeof(data));

    TEST_ASSERT_EQUAL(MODBUS_ERROR_INVALID_PARAM,
                      modbus_slave_process_pdu(NULL, &request, &response));
    TEST_ASSERT_EQUAL(MODBUS_ERROR_INVALID_PARAM,
                      modbus_slave_process_pdu(&s_ctx, NULL, &response));
    TEST_ASSERT_EQUAL(MODBUS_ERROR_INVALID_PARAM,
                      modbus_slave_process_pdu(&s_ctx, &request, NULL));
}

void test_core_process_not_initialized(void)
{
    modbus_context_t ctx;
    modbus_pdu_t     request;
    modbus_pdu_t     response;
    uint8_t          data[4] = {0x00, 0x00, 0x00, 0x01};

    (void)memset(&ctx, 0, sizeof(ctx)); /* initialized == false */
    make_request(&request, MODBUS_FC_READ_HOLDING_REGISTERS, data, sizeof(data));

    TEST_ASSERT_EQUAL(MODBUS_ERROR_NOT_INITIALIZED,
                      modbus_slave_process_pdu(&ctx, &request, &response));
}

/* ==========================================================================
 * Test Cases - FC01 Read Coils
 * ========================================================================== */

void test_core_fc01_valid(void)
{
    modbus_pdu_t request;
    modbus_pdu_t response;

    core_setup();
    make_read_request(&request, MODBUS_FC_READ_COILS, 0U, 8U);
    TEST_ASSERT_EQUAL(MODBUS_OK,
                      modbus_slave_process_pdu(&s_ctx, &request, &response));

    /* Response: FC echo + byte count + packed bits */
    TEST_ASSERT_FALSE(modbus_pdu_is_exception(&response));
    TEST_ASSERT_EQUAL_HEX8(MODBUS_FC_READ_COILS, response.function_code);
    TEST_ASSERT_EQUAL_UINT16(2U, response.data_length);
    TEST_ASSERT_EQUAL_HEX8(0x01U, response.data[0]); /* 8 coils -> 1 byte */
}

void test_core_fc01_quantity_zero(void)
{
    modbus_pdu_t request;
    modbus_pdu_t response;

    core_setup();
    make_read_request(&request, MODBUS_FC_READ_COILS, 0U, 0U);
    TEST_ASSERT_EQUAL(MODBUS_OK,
                      modbus_slave_process_pdu(&s_ctx, &request, &response));
    assert_exception(&response, MODBUS_FC_READ_COILS,
                     MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
}

void test_core_fc01_quantity_too_large(void)
{
    modbus_pdu_t request;
    modbus_pdu_t response;

    core_setup();
    /* 2001 coils > MAX_READ_COILS (2000) */
    make_read_request(&request, MODBUS_FC_READ_COILS, 0U, 2001U);
    TEST_ASSERT_EQUAL(MODBUS_OK,
                      modbus_slave_process_pdu(&s_ctx, &request, &response));
    assert_exception(&response, MODBUS_FC_READ_COILS,
                     MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
}

/* ==========================================================================
 * Test Cases - FC03 Read Holding Registers
 * ========================================================================== */

void test_core_fc03_valid(void)
{
    modbus_pdu_t request;
    modbus_pdu_t response;

    core_setup();
    make_read_request(&request, MODBUS_FC_READ_HOLDING_REGISTERS, 0U, 2U);
    TEST_ASSERT_EQUAL(MODBUS_OK,
                      modbus_slave_process_pdu(&s_ctx, &request, &response));

    /* Response: FC echo + byte count (2 regs -> 4 bytes) + data */
    TEST_ASSERT_FALSE(modbus_pdu_is_exception(&response));
    TEST_ASSERT_EQUAL_HEX8(MODBUS_FC_READ_HOLDING_REGISTERS,
                           response.function_code);
    TEST_ASSERT_EQUAL_UINT16(5U, response.data_length);
    TEST_ASSERT_EQUAL_HEX8(0x04U, response.data[0]);
}

void test_core_fc03_quantity_zero(void)
{
    modbus_pdu_t request;
    modbus_pdu_t response;

    core_setup();
    make_read_request(&request, MODBUS_FC_READ_HOLDING_REGISTERS, 0U, 0U);
    TEST_ASSERT_EQUAL(MODBUS_OK,
                      modbus_slave_process_pdu(&s_ctx, &request, &response));
    assert_exception(&response, MODBUS_FC_READ_HOLDING_REGISTERS,
                     MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
}

void test_core_fc03_quantity_too_large(void)
{
    modbus_pdu_t request;
    modbus_pdu_t response;

    core_setup();
    /* 126 registers > MAX_READ_REGISTERS (125) */
    make_read_request(&request, MODBUS_FC_READ_HOLDING_REGISTERS, 0U, 126U);
    TEST_ASSERT_EQUAL(MODBUS_OK,
                      modbus_slave_process_pdu(&s_ctx, &request, &response));
    assert_exception(&response, MODBUS_FC_READ_HOLDING_REGISTERS,
                     MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
}

/* ==========================================================================
 * Test Cases - FC05 Write Single Coil
 * ========================================================================== */

void test_core_fc05_valid(void)
{
    modbus_pdu_t request;
    modbus_pdu_t response;

    core_setup();
    TEST_ASSERT_EQUAL(MODBUS_OK,
                      modbus_pdu_encode_write_single_coil(&request, 5U, true));
    TEST_ASSERT_EQUAL(MODBUS_OK,
                      modbus_slave_process_pdu(&s_ctx, &request, &response));

    /* Response echoes request: FC + addr + 0xFF00 */
    TEST_ASSERT_FALSE(modbus_pdu_is_exception(&response));
    TEST_ASSERT_EQUAL_HEX8(MODBUS_FC_WRITE_SINGLE_COIL, response.function_code);
    TEST_ASSERT_EQUAL_UINT16(4U, response.data_length);
    TEST_ASSERT_EQUAL_HEX8(0x00U, response.data[0]);
    TEST_ASSERT_EQUAL_HEX8(0x05U, response.data[1]);
    TEST_ASSERT_EQUAL_HEX8(0xFFU, response.data[2]);
    TEST_ASSERT_EQUAL_HEX8(0x00U, response.data[3]);
}

/* ==========================================================================
 * Test Cases - FC15 Write Multiple Coils
 * ========================================================================== */

void test_core_fc15_valid(void)
{
    modbus_pdu_t request;
    modbus_pdu_t response;
    uint8_t      values[1] = {0xA5U};

    core_setup();
    make_write_multi_coils_request(&request, 0U, 8U, values, 1U);
    TEST_ASSERT_EQUAL(MODBUS_OK,
                      modbus_slave_process_pdu(&s_ctx, &request, &response));

    /* Response: FC + start addr + quantity */
    TEST_ASSERT_FALSE(modbus_pdu_is_exception(&response));
    TEST_ASSERT_EQUAL_HEX8(MODBUS_FC_WRITE_MULTIPLE_COILS,
                           response.function_code);
    TEST_ASSERT_EQUAL_UINT16(4U, response.data_length);
    TEST_ASSERT_EQUAL_HEX8(0x00U, response.data[0]);
    TEST_ASSERT_EQUAL_HEX8(0x00U, response.data[1]);
    TEST_ASSERT_EQUAL_HEX8(0x00U, response.data[2]);
    TEST_ASSERT_EQUAL_HEX8(0x08U, response.data[3]);
}

void test_core_fc15_quantity_zero(void)
{
    modbus_pdu_t request;
    modbus_pdu_t response;
    uint8_t      values[1] = {0x00U};

    core_setup();
    make_write_multi_coils_request(&request, 0U, 0U, values, 1U);
    TEST_ASSERT_EQUAL(MODBUS_OK,
                      modbus_slave_process_pdu(&s_ctx, &request, &response));
    assert_exception(&response, MODBUS_FC_WRITE_MULTIPLE_COILS,
                     MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
}

void test_core_fc15_quantity_too_large(void)
{
    modbus_pdu_t request;
    modbus_pdu_t response;
    uint8_t      values[246]; /* ceil(1969/8) = 246 bytes, zero-filled */

    (void)memset(values, 0, sizeof(values));
    core_setup();
    /* 1969 coils > MAX_WRITE_COILS (1968) */
    make_write_multi_coils_request(&request, 0U, 1969U, values,
                                   (uint8_t)((1969U + 7U) / 8U));
    TEST_ASSERT_EQUAL(MODBUS_OK,
                      modbus_slave_process_pdu(&s_ctx, &request, &response));
    assert_exception(&response, MODBUS_FC_WRITE_MULTIPLE_COILS,
                     MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
}

/* ==========================================================================
 * Test Cases - FC16 Write Multiple Registers
 * ========================================================================== */

void test_core_fc16_valid(void)
{
    modbus_pdu_t request;
    modbus_pdu_t response;
    uint16_t     values[2] = {0x000AU, 0x0102U};

    core_setup();
    make_write_multi_regs_request(&request, 1U, 2U, values);
    TEST_ASSERT_EQUAL(MODBUS_OK,
                      modbus_slave_process_pdu(&s_ctx, &request, &response));

    /* Response: FC + start addr + quantity */
    TEST_ASSERT_FALSE(modbus_pdu_is_exception(&response));
    TEST_ASSERT_EQUAL_HEX8(MODBUS_FC_WRITE_MULTIPLE_REGISTERS,
                           response.function_code);
    TEST_ASSERT_EQUAL_UINT16(4U, response.data_length);
    TEST_ASSERT_EQUAL_HEX8(0x00U, response.data[0]);
    TEST_ASSERT_EQUAL_HEX8(0x01U, response.data[1]);
    TEST_ASSERT_EQUAL_HEX8(0x00U, response.data[2]);
    TEST_ASSERT_EQUAL_HEX8(0x02U, response.data[3]);
}

void test_core_fc16_quantity_zero(void)
{
    modbus_pdu_t request;
    modbus_pdu_t response;
    uint16_t     values[1] = {0x0000U};

    core_setup();
    make_write_multi_regs_request(&request, 0U, 0U, values);
    TEST_ASSERT_EQUAL(MODBUS_OK,
                      modbus_slave_process_pdu(&s_ctx, &request, &response));
    assert_exception(&response, MODBUS_FC_WRITE_MULTIPLE_REGISTERS,
                     MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
}

void test_core_fc16_quantity_too_large(void)
{
    modbus_pdu_t request;
    modbus_pdu_t response;
    uint16_t     values[124]; /* 124 regs > MAX_WRITE_REGISTERS (123) */

    (void)memset(values, 0, sizeof(values));
    core_setup();
    make_write_multi_regs_request(&request, 0U, 124U, values);
    TEST_ASSERT_EQUAL(MODBUS_OK,
                      modbus_slave_process_pdu(&s_ctx, &request, &response));
    assert_exception(&response, MODBUS_FC_WRITE_MULTIPLE_REGISTERS,
                     MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
}

/* ==========================================================================
 * Test Cases - Unsupported Function Code
 * ========================================================================== */

void test_core_unsupported_fc(void)
{
    modbus_pdu_t request;
    modbus_pdu_t response;
    uint8_t      data[2] = {0x00, 0x00};

    core_setup();
    /* FC 0x42 is not implemented */
    make_request(&request, 0x42U, data, sizeof(data));
    TEST_ASSERT_EQUAL(MODBUS_OK,
                      modbus_slave_process_pdu(&s_ctx, &request, &response));
    assert_exception(&response, 0x42U, MODBUS_EXCEPTION_ILLEGAL_FUNCTION);
}
