/**
 * @file test_modbus_crc.c
 * @brief Unity unit tests for Modbus CRC-16 module
 *
 * Tests the CRC-16 calculation and verification functions used in
 * Modbus RTU protocol. All expected CRC values are known-answer vectors
 * computed independently with the CRC-16/MODBUS algorithm
 * (poly 0xA001, init 0xFFFF, reflected, no final XOR).
 *
 * @copyright Copyright (c) 2026
 */

#include "unity.h"
#include "modbus_types.h"
#include <string.h>

/* ==========================================================================
 * External Function Declarations
 * ========================================================================== */

extern uint16_t modbus_crc16(const uint8_t* data, uint16_t length);
extern bool modbus_crc16_verify(const uint8_t* data, uint16_t length);

/* ==========================================================================
 * Test Cases
 * ========================================================================== */

/**
 * @brief Test CRC-16 with empty data
 *
 * Empty data should return initial CRC value (0xFFFF)
 */
void test_crc16_empty_data(void)
{
    uint8_t data[] = {0};
    uint16_t crc = modbus_crc16(data, 0);

    /* Empty data returns initial CRC value */
    TEST_ASSERT_EQUAL_HEX16(0xFFFF, crc);
}

/**
 * @brief Test CRC-16 with single byte
 *
 * Known test vector: single byte 0x01 -> CRC-16/MODBUS = 0x807E
 */
void test_crc16_single_byte(void)
{
    uint8_t data[] = {0x01};
    uint16_t crc = modbus_crc16(data, 1);

    /* CRC-16/MODBUS of {0x01} = 0x807E (wire: 7E 80) */
    TEST_ASSERT_EQUAL_HEX16(0x807E, crc);
}

/**
 * @brief Test CRC-16 with known Modbus test vector
 *
 * Standard Modbus example: Read Holding Registers request
 * Address=0x01, FC=0x03, Start=0x0000, Quantity=0x000A
 * CRC-16/MODBUS = 0xCDC5 (wire low byte first: C5 CD)
 */
void test_crc16_known_vector_modbus(void)
{
    /* Modbus RTU frame without CRC: Read 10 holding registers from address 0 */
    uint8_t data[] = {0x01, 0x03, 0x00, 0x00, 0x00, 0x0A};
    uint16_t crc = modbus_crc16(data, sizeof(data));

    /* Expected CRC: 0xCDC5 (transmitted as low byte 0xC5, high byte 0xCD) */
    TEST_ASSERT_EQUAL_HEX16(0xCDC5, crc);
}

/**
 * @brief Test CRC-16 with ASCII string "123456789"
 *
 * Standard CRC-16/MODBUS check value for "123456789" = 0x4B37
 */
void test_crc16_known_vector_ascii(void)
{
    uint8_t data[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    uint16_t crc = modbus_crc16(data, sizeof(data));

    /* CRC-16/MODBUS of "123456789" = 0x4B37 (wire: 37 4B) */
    TEST_ASSERT_EQUAL_HEX16(0x4B37, crc);
}

/**
 * @brief Known-answer vector table: input bytes -> expected CRC-16/MODBUS
 *
 * All expected values computed independently with poly 0xA001, init 0xFFFF.
 * Wire order is low byte first (as transmitted on the RTU bus).
 */
void test_crc16_known_answer_vectors(void)
{
    static const struct
    {
        const uint8_t* data;
        uint16_t       length;
        uint16_t       expected_crc;
        uint8_t        wire_low;  /* low byte transmitted first */
        uint8_t        wire_high; /* high byte transmitted second */
    } vectors[] = {
        /* Empty input -> init value */
        {(const uint8_t*)"", 0U, 0xFFFFU, 0xFFU, 0xFFU},
        /* Single byte 0x01 */
        {(const uint8_t*)"\x01", 1U, 0x807EU, 0x7EU, 0x80U},
        /* FC03 read HR addr 0 count 1: 01 03 00 00 00 01 -> 0x0A84 */
        {(const uint8_t*)"\x01\x03\x00\x00\x00\x01", 6U, 0x0A84U, 0x84U, 0x0AU},
        /* FC03 read HR addr 0 count 10: 01 03 00 00 00 0A -> 0xCDC5 */
        {(const uint8_t*)"\x01\x03\x00\x00\x00\x0A", 6U, 0xCDC5U, 0xC5U, 0xCDU},
        /* FC01 read coils addr 0 count 8: 01 01 00 00 00 08 -> 0xCC3D */
        {(const uint8_t*)"\x01\x01\x00\x00\x00\x08", 6U, 0xCC3DU, 0x3DU, 0xCCU},
        /* FC05 write coil ON addr 5: 01 05 00 05 FF 00 -> 0x3B9C */
        {(const uint8_t*)"\x01\x05\x00\x05\xFF\x00", 6U, 0x3B9CU, 0x9CU, 0x3BU},
        /* FC15 write 10 coils: 01 0F 00 00 00 0A 02 CD 01 -> 0x6870 */
        {(const uint8_t*)"\x01\x0F\x00\x00\x00\x0A\x02\xCD\x01",
         9U, 0x6870U, 0x70U, 0x68U},
        /* FC16 write 2 regs addr 0: 01 10 00 00 00 02 04 00 0A 01 02
         * -> 0xFC53 */
        {(const uint8_t*)"\x01\x10\x00\x00\x00\x02\x04\x00\x0A\x01\x02",
         11U, 0xFC53U, 0x53U, 0xFCU},
        /* CRC-16/MODBUS check value for "123456789" -> 0x4B37 */
        {(const uint8_t*)"123456789", 9U, 0x4B37U, 0x37U, 0x4BU},
    };
    uint16_t i;

    for (i = 0U; i < (uint16_t)(sizeof(vectors) / sizeof(vectors[0])); i++)
    {
        uint16_t crc = modbus_crc16(vectors[i].data, vectors[i].length);
        TEST_ASSERT_EQUAL_HEX16(vectors[i].expected_crc, crc);
        /* Verify wire byte order: low byte first, high byte second */
        TEST_ASSERT_EQUAL_HEX8(vectors[i].wire_low,
                               (uint8_t)(crc & 0xFFU));
        TEST_ASSERT_EQUAL_HEX8(vectors[i].wire_high,
                               (uint8_t)((crc >> 8) & 0xFFU));
    }
}

/**
 * @brief Test CRC-16 verification with valid frame
 *
 * Complete RTU frame with correct CRC should verify successfully
 */
void test_crc16_verify_valid(void)
{
    /* Complete Modbus RTU frame with CRC */
    /* Read 10 holding registers from address 0, CRC = 0xCDC5 (wire: C5 CD) */
    uint8_t frame[] = {0x01, 0x03, 0x00, 0x00, 0x00, 0x0A, 0xC5, 0xCD};

    bool result = modbus_crc16_verify(frame, sizeof(frame));

    TEST_ASSERT_TRUE(result);
}

/**
 * @brief Test CRC-16 verification with invalid frame
 *
 * Frame with incorrect CRC should fail verification
 */
void test_crc16_verify_invalid(void)
{
    /* Frame with wrong CRC (0xFFFF instead of 0xCDC5) */
    uint8_t frame[] = {0x01, 0x03, 0x00, 0x00, 0x00, 0x0A, 0xFF, 0xFF};

    bool result = modbus_crc16_verify(frame, sizeof(frame));

    TEST_ASSERT_FALSE(result);
}

/**
 * @brief Test CRC-16 with NULL pointer
 *
 * NULL data pointer should return initial CRC value
 */
void test_crc16_null_pointer(void)
{
    uint16_t crc = modbus_crc16(NULL, 10);

    /* NULL pointer returns initial CRC value */
    TEST_ASSERT_EQUAL_HEX16(0xFFFF, crc);
}

/**
 * @brief Test CRC-16 with large buffer
 *
 * Test with 256 bytes of pattern 0x00..0xFF
 * Known-answer: CRC-16/MODBUS of bytes 0..255 = 0xDE6C (wire: 6C DE)
 */
void test_crc16_large_buffer(void)
{
    uint8_t data[256];
    int i;

    for (i = 0; i < 256; i++)
    {
        data[i] = (uint8_t)(i & 0xFF);
    }

    uint16_t crc = modbus_crc16(data, sizeof(data));

    TEST_ASSERT_EQUAL_HEX16(0xDE6C, crc);
}

/**
 * @brief Test CRC-16 with Write Single Coil frame
 *
 * FC05: Write Single Coil ON at address 0x00AC
 * Frame 01 05 00 AC FF 00 -> CRC-16/MODBUS = 0x1B4C (wire: 4C 1B)
 */
void test_crc16_write_single_coil(void)
{
    /* Write Single Coil: Address=1, FC=05, Coil=0x00AC, Value=0xFF00 */
    uint8_t data[] = {0x01, 0x05, 0x00, 0xAC, 0xFF, 0x00};
    uint16_t crc = modbus_crc16(data, sizeof(data));

    /* Hardcoded known-answer, not self-referential */
    TEST_ASSERT_EQUAL_HEX16(0x1B4C, crc);

    /* Verify the complete frame with the hardcoded CRC bytes appended */
    uint8_t frame[8];
    memcpy(frame, data, 6);
    frame[6] = 0x4C; /* CRC low byte (wire first) */
    frame[7] = 0x1B; /* CRC high byte (wire second) */

    TEST_ASSERT_TRUE(modbus_crc16_verify(frame, sizeof(frame)));
}

/**
 * @brief Test CRC-16 with Write Multiple Registers frame
 *
 * FC16: Write Multiple Registers
 * Frame 01 10 00 01 00 02 04 00 0A 01 02 -> CRC = 0x3092 (wire: 92 30)
 */
void test_crc16_write_multiple_registers(void)
{
    /* Write Multiple Registers: Address=1, FC=16, Start=0x0001, Qty=2, Bytes=4, Data */
    uint8_t data[] = {0x01, 0x10, 0x00, 0x01, 0x00, 0x02, 0x04,
                      0x00, 0x0A, 0x01, 0x02};
    uint16_t crc = modbus_crc16(data, sizeof(data));

    /* Hardcoded known-answer */
    TEST_ASSERT_EQUAL_HEX16(0x3092, crc);

    /* Verify the frame with the hardcoded CRC bytes appended */
    uint8_t frame[13];
    memcpy(frame, data, 11);
    frame[11] = 0x92; /* CRC low byte */
    frame[12] = 0x30; /* CRC high byte */

    TEST_ASSERT_TRUE(modbus_crc16_verify(frame, sizeof(frame)));
}

/**
 * @brief Test CRC-16 consistency
 *
 * Same data should always produce same CRC (deterministic)
 */
void test_crc16_consistency(void)
{
    uint8_t data[] = {0x01, 0x03, 0x00, 0x00, 0x00, 0x0A};

    uint16_t crc1 = modbus_crc16(data, sizeof(data));
    uint16_t crc2 = modbus_crc16(data, sizeof(data));
    uint16_t crc3 = modbus_crc16(data, sizeof(data));

    TEST_ASSERT_EQUAL_HEX16(crc1, crc2);
    TEST_ASSERT_EQUAL_HEX16(crc2, crc3);
    /* Also matches the known vector */
    TEST_ASSERT_EQUAL_HEX16(0xCDC5, crc1);
}

/**
 * @brief Test CRC-16 with response frame
 *
 * FC03 Response: Read Holding Registers response
 * Frame 01 03 04 00 01 00 02 -> CRC = 0x322A (wire: 2A 32)
 */
void test_crc16_response_frame(void)
{
    /* Response: Address=1, FC=03, ByteCount=4, Data=0x0001, 0x0002 */
    uint8_t data[] = {0x01, 0x03, 0x04, 0x00, 0x01, 0x00, 0x02};
    uint16_t crc = modbus_crc16(data, sizeof(data));

    /* Hardcoded known-answer */
    TEST_ASSERT_EQUAL_HEX16(0x322A, crc);

    /* Build complete frame with hardcoded CRC bytes */
    uint8_t frame[9];
    memcpy(frame, data, 7);
    frame[7] = 0x2A; /* CRC low byte */
    frame[8] = 0x32; /* CRC high byte */

    /* Verify */
    TEST_ASSERT_TRUE(modbus_crc16_verify(frame, sizeof(frame)));
}

/**
 * @brief Test CRC-16 with exception response
 *
 * Exception response frame 01 83 02 -> CRC = 0xF1C0 (wire: C0 F1)
 */
void test_crc16_exception_frame(void)
{
    /* Exception: Address=1, FC=0x83 (FC03+0x80), Exception=0x02 */
    uint8_t data[] = {0x01, 0x83, 0x02};
    uint16_t crc = modbus_crc16(data, sizeof(data));

    /* Hardcoded known-answer */
    TEST_ASSERT_EQUAL_HEX16(0xF1C0, crc);

    /* Build complete frame with hardcoded CRC bytes */
    uint8_t frame[5];
    memcpy(frame, data, 3);
    frame[3] = 0xC0; /* CRC low byte */
    frame[4] = 0xF1; /* CRC high byte */

    /* Verify */
    TEST_ASSERT_TRUE(modbus_crc16_verify(frame, sizeof(frame)));
}

/**
 * @brief Test CRC-16 verify with minimum frame size
 *
 * Minimum RTU frame: Address + FC + CRC = 4 bytes
 * Frame 01 03 -> CRC = 0x2140 (wire: 40 21)
 */
void test_crc16_verify_minimum_frame(void)
{
    /* Minimum frame: just address and function code */
    uint8_t data[] = {0x01, 0x03};
    uint16_t crc = modbus_crc16(data, sizeof(data));

    /* Hardcoded known-answer */
    TEST_ASSERT_EQUAL_HEX16(0x2140, crc);

    uint8_t frame[4];
    frame[0] = 0x01;
    frame[1] = 0x03;
    frame[2] = 0x40; /* CRC low byte */
    frame[3] = 0x21; /* CRC high byte */

    TEST_ASSERT_TRUE(modbus_crc16_verify(frame, sizeof(frame)));
}

/**
 * @brief Test CRC-16 verify with frame too short
 *
 * Frame shorter than minimum should fail
 */
void test_crc16_verify_frame_too_short(void)
{
    uint8_t frame[] = {0x01, 0x03};  /* Only 2 bytes, need at least 4 */

    bool result = modbus_crc16_verify(frame, sizeof(frame));

    /* Should fail because frame is too short for CRC verification */
    TEST_ASSERT_FALSE(result);
}
