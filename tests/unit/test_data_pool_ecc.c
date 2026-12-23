/**
 * @file test_data_pool_ecc.c
 * @brief Unity unit tests for Hamming(8,4) SECDED encoder/decoder.
 *
 * Covers usage-based round-trip, exhaustive single-bit error correction,
 * multi-nibble correction, double-bit error detection, and negative argument
 * validation.
 *
 * @copyright Copyright (c) 2026
 */

#include <stdint.h>
#include <string.h>

#include "data_pool_ecc.h"
#include "unity.h"

/* ========================================================================== */
/*                 Usage-Based ECC Tests                                      */
/* ========================================================================== */

/**
 * @brief Encode and decode all 256 possible byte values with zero errors.
 */
void test_ecc_roundtrip_all_byte_values(void)
{
    uint16_t val;

    for (val = 0U; val <= 0xFFU; val += 1U)
    {
        uint8_t  raw_in  = (uint8_t)val;
        uint8_t  enc[2]  = {0U, 0U};
        uint8_t  raw_out = 0U;
        size_t   enc_len = 0U;
        size_t   dec_len = 0U;
        uint32_t corr    = 99U;
        uint32_t uncorr  = 99U;

        DataPool_StatusType st =
            DataPool_EccEncode(&raw_in, 1U, enc, sizeof(enc), &enc_len);
        TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, st);
        TEST_ASSERT_EQUAL_UINT(2U, enc_len);

        st = DataPool_EccDecode(enc, enc_len, &raw_out, 1U, &dec_len, &corr,
                                &uncorr);
        TEST_ASSERT_EQUAL_INT(DATA_POOL_OK, st);
        TEST_ASSERT_EQUAL_UINT(1U, dec_len);
        TEST_ASSERT_EQUAL_UINT32(0U, corr);
        TEST_ASSERT_EQUAL_UINT32(0U, uncorr);
        TEST_ASSERT_EQUAL_HEX8(raw_in, raw_out);
    }
}

/**
 * @brief Encode and decode a multi-byte payload with NULL optional pointers.
 */
void test_ecc_roundtrip_multibyte_null_optional_outs(void)
{
    const uint8_t payload[8] = {0xDE, 0xAD, 0xBE, 0xEF, 0x01, 0x23, 0x45, 0x67};
    uint8_t       encoded[16];
    uint8_t       decoded[8];

    (void)memset(encoded, 0, sizeof(encoded));
    (void)memset(decoded, 0, sizeof(decoded));

    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_EccEncode(payload, sizeof(payload), encoded,
                                             sizeof(encoded), NULL));
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_OK, DataPool_EccDecode(encoded, sizeof(encoded), decoded,
                                         sizeof(decoded), NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(payload, decoded, sizeof(payload));
}

/**
 * @brief Zero-length buffer succeeds cleanly with 0 output length.
 */
void test_ecc_zero_length_roundtrip(void)
{
    uint8_t  dummy_in[1]  = {0x5A};
    uint8_t  dummy_out[2] = {0x00, 0x00};
    size_t   enc_len      = 99U;
    size_t   dec_len      = 99U;
    uint32_t corr         = 99U;
    uint32_t uncorr       = 99U;

    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_EccEncode(dummy_in, 0U, dummy_out,
                                             sizeof(dummy_out), &enc_len));
    TEST_ASSERT_EQUAL_UINT(0U, enc_len);

    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_OK,
        DataPool_EccDecode(dummy_out, 0U, dummy_in, sizeof(dummy_in), &dec_len,
                           &corr, &uncorr));
    TEST_ASSERT_EQUAL_UINT(0U, dec_len);
    TEST_ASSERT_EQUAL_UINT32(0U, corr);
    TEST_ASSERT_EQUAL_UINT32(0U, uncorr);
}

/**
 * @brief Exhaustively flip every single bit (0..7) in both high and low nibble
 *        codewords across all 16 nibble values and verify exact correction.
 */
void test_ecc_single_bit_correction_exhaustive(void)
{
    uint8_t nibble;
    uint8_t bit_pos;

    for (nibble = 0U; nibble < 16U; nibble += 1U)
    {
        uint8_t raw_in = (uint8_t)((nibble << 4U) | (uint8_t)(0x0FU - nibble));
        uint8_t clean_enc[2];

        TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                              DataPool_EccEncode(&raw_in, 1U, clean_enc,
                                                 sizeof(clean_enc), NULL));

        for (bit_pos = 0U; bit_pos < 8U; bit_pos += 1U)
        {
            uint8_t  corrupted[2];
            uint8_t  raw_out = 0U;
            uint32_t corr    = 0U;
            uint32_t uncorr  = 0U;

            /* Flip single bit in high-nibble codeword */
            corrupted[0] = (uint8_t)(clean_enc[0] ^ (uint8_t)(1U << bit_pos));
            corrupted[1] = clean_enc[1];

            TEST_ASSERT_EQUAL_INT(
                DATA_POOL_OK_CORRECTED,
                DataPool_EccDecode(corrupted, sizeof(corrupted), &raw_out, 1U,
                                   NULL, &corr, &uncorr));
            TEST_ASSERT_EQUAL_HEX8(raw_in, raw_out);
            TEST_ASSERT_EQUAL_UINT32(1U, corr);
            TEST_ASSERT_EQUAL_UINT32(0U, uncorr);

            /* Flip single bit in low-nibble codeword */
            corrupted[0] = clean_enc[0];
            corrupted[1] = (uint8_t)(clean_enc[1] ^ (uint8_t)(1U << bit_pos));
            raw_out      = 0U;
            corr         = 0U;
            uncorr       = 0U;

            TEST_ASSERT_EQUAL_INT(
                DATA_POOL_OK_CORRECTED,
                DataPool_EccDecode(corrupted, sizeof(corrupted), &raw_out, 1U,
                                   NULL, &corr, &uncorr));
            TEST_ASSERT_EQUAL_HEX8(raw_in, raw_out);
            TEST_ASSERT_EQUAL_UINT32(1U, corr);
            TEST_ASSERT_EQUAL_UINT32(0U, uncorr);
        }
    }
}

/**
 * @brief Single-bit errors in multiple distinct nibbles are all corrected.
 */
void test_ecc_multiple_nibbles_single_bit_correction(void)
{
    const uint8_t payload[4] = {0x12, 0x34, 0x56, 0x78};
    uint8_t       encoded[8];
    uint8_t       decoded[4];
    uint32_t      corr   = 0U;
    uint32_t      uncorr = 0U;

    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_EccEncode(payload, sizeof(payload), encoded,
                                             sizeof(encoded), NULL));

    /* Flip 1 bit in 3 different codewords (including overall parity bit 7) */
    encoded[0] ^= (uint8_t)(1U << 0U);
    encoded[3] ^= (uint8_t)(1U << 4U);
    encoded[7] ^= (uint8_t)(1U << 7U);

    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_OK_CORRECTED,
        DataPool_EccDecode(encoded, sizeof(encoded), decoded, sizeof(decoded),
                           NULL, &corr, &uncorr));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(payload, decoded, sizeof(payload));
    TEST_ASSERT_EQUAL_UINT32(3U, corr);
    TEST_ASSERT_EQUAL_UINT32(0U, uncorr);
}

/* ========================================================================== */
/*                 Negative ECC Tests                                         */
/* ========================================================================== */

/**
 * @brief Exhaustively flip every pair of 2 bits (b1, b2) in a codeword and
 *        verify uncorrectable double-bit error detection.
 */
void test_ecc_double_bit_detection_exhaustive(void)
{
    uint8_t raw_in = 0xA5U;
    uint8_t clean_enc[2];
    uint8_t b1;
    uint8_t b2;

    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_OK,
        DataPool_EccEncode(&raw_in, 1U, clean_enc, sizeof(clean_enc), NULL));

    for (b1 = 0U; b1 < 8U; b1 += 1U)
    {
        for (b2 = (uint8_t)(b1 + 1U); b2 < 8U; b2 += 1U)
        {
            uint8_t  corrupted[2];
            uint8_t  raw_out = 0U;
            uint32_t corr    = 0U;
            uint32_t uncorr  = 0U;
            uint8_t  mask    = (uint8_t)((1U << b1) | (1U << b2));

            corrupted[0] = (uint8_t)(clean_enc[0] ^ mask);
            corrupted[1] = clean_enc[1];

            TEST_ASSERT_EQUAL_INT(
                DATA_POOL_ERR_CORRUPT,
                DataPool_EccDecode(corrupted, sizeof(corrupted), &raw_out, 1U,
                                   NULL, &corr, &uncorr));
            TEST_ASSERT_EQUAL_UINT32(0U, corr);
            TEST_ASSERT_EQUAL_UINT32(1U, uncorr);
        }
    }
}

/**
 * @brief Mixed 1-bit error in one nibble and 2-bit error in another returns
 *        DATA_POOL_ERR_CORRUPT while accurately reporting both counts.
 */
void test_ecc_mixed_single_and_double_bit_errors(void)
{
    const uint8_t payload[2] = {0x3C, 0xC3};
    uint8_t       encoded[4];
    uint8_t       decoded[2] = {0U, 0U};
    uint32_t      corr       = 0U;
    uint32_t      uncorr     = 0U;

    TEST_ASSERT_EQUAL_INT(DATA_POOL_OK,
                          DataPool_EccEncode(payload, sizeof(payload), encoded,
                                             sizeof(encoded), NULL));

    /* 1-bit error on codeword 0, 2-bit error on codeword 3 */
    encoded[0] ^= (uint8_t)(1U << 2U);
    encoded[3] ^= (uint8_t)((1U << 1U) | (1U << 5U));

    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_ERR_CORRUPT,
        DataPool_EccDecode(encoded, sizeof(encoded), decoded, sizeof(decoded),
                           NULL, &corr, &uncorr));
    TEST_ASSERT_EQUAL_UINT32(1U, corr);
    TEST_ASSERT_EQUAL_UINT32(1U, uncorr);
}

/**
 * @brief Negative argument validation for DataPool_EccEncode().
 */
void test_ecc_encode_invalid_args(void)
{
    uint8_t in_buf[4]  = {1U, 2U, 3U, 4U};
    uint8_t out_buf[8] = {0U};
    size_t  actual_len = 123U;

    /* NULL input */
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_INVALID_ARG,
                          DataPool_EccEncode(NULL, sizeof(in_buf), out_buf,
                                             sizeof(out_buf), &actual_len));

    /* NULL output */
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_INVALID_ARG,
                          DataPool_EccEncode(in_buf, sizeof(in_buf), NULL,
                                             sizeof(out_buf), &actual_len));

    /* Output buffer too small (needs 8, given 7) */
    actual_len = 123U;
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_ERR_INVALID_ARG,
        DataPool_EccEncode(in_buf, sizeof(in_buf), out_buf, 7U, &actual_len));
    TEST_ASSERT_EQUAL_UINT(0U, actual_len);
}

/**
 * @brief Negative argument validation for DataPool_EccDecode().
 */
void test_ecc_decode_invalid_args(void)
{
    uint8_t in_buf[8]  = {0U};
    uint8_t out_buf[4] = {0U};

    /* NULL input */
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_ERR_INVALID_ARG,
        DataPool_EccDecode(NULL, sizeof(in_buf), out_buf, sizeof(out_buf), NULL,
                           NULL, NULL));

    /* NULL output */
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_ERR_INVALID_ARG,
        DataPool_EccDecode(in_buf, sizeof(in_buf), NULL, sizeof(out_buf), NULL,
                           NULL, NULL));

    /* Odd input length */
    TEST_ASSERT_EQUAL_INT(
        DATA_POOL_ERR_INVALID_ARG,
        DataPool_EccDecode(in_buf, 3U, out_buf, sizeof(out_buf), NULL, NULL,
                           NULL));

    /* Output buffer too small (needs 4, given 3) */
    TEST_ASSERT_EQUAL_INT(DATA_POOL_ERR_INVALID_ARG,
                          DataPool_EccDecode(in_buf, sizeof(in_buf), out_buf,
                                             3U, NULL, NULL, NULL));
}
