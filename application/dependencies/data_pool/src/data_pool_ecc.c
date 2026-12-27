/**
 * @file data_pool_ecc.c
 * @brief MISRA-compliant Hamming(8,4) SECDED encoder/decoder.
 */

#include "data_pool_ecc.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ========================================================================== */
/*                 Private Function Prototypes                                */
/* ========================================================================== */

static uint8_t             ComputeParity7(uint32_t h7);
static uint8_t             EncodeNibble(uint8_t nibble);
static DataPool_StatusType DecodeByte(uint8_t  codeword,
                                      uint8_t *decoded_nibble);

/* ========================================================================== */
/*                 Private Functions                                          */
/* ========================================================================== */

static uint8_t ComputeParity7(uint32_t h7)
{
    uint32_t parity = 0U;
    uint32_t bit_idx;

    for (bit_idx = 0U; bit_idx < 7U; bit_idx += 1U)
    {
        parity ^= ((h7 >> bit_idx) & 1U);
    }

    return (uint8_t)(parity & 1U);
}

static uint8_t EncodeNibble(uint8_t nibble)
{
    uint32_t nib = (uint32_t)nibble & 0x0FU;
    uint32_t d1  = (nib >> 3U) & 1U;
    uint32_t d2  = (nib >> 2U) & 1U;
    uint32_t d3  = (nib >> 1U) & 1U;
    uint32_t d4  = nib & 1U;

    uint32_t p1 = d1 ^ d2 ^ d4;
    uint32_t p2 = d1 ^ d3 ^ d4;
    uint32_t p3 = d2 ^ d3 ^ d4;

    /* 7-bit Hamming(7,4): P1 P2 D1 P3 D2 D3 D4 */
    uint32_t h7 = (p1 << 6U) | (p2 << 5U) | (d1 << 4U) | (p3 << 3U) |
                  (d2 << 2U) | (d3 << 1U) | d4;

    uint32_t p_all = (uint32_t)ComputeParity7(h7);
    uint32_t cw    = h7 | (p_all << 7U);

    return (uint8_t)(cw & 0xFFU);
}

static DataPool_StatusType DecodeByte(uint8_t codeword, uint8_t *decoded_nibble)
{
    DataPool_StatusType status = DATA_POOL_OK;
    uint32_t            cw     = (uint32_t)codeword;
    uint32_t            p_rx   = (cw >> 7U) & 1U;
    uint32_t            h7     = cw & 0x7FU;

    uint32_t r1 = (h7 >> 6U) & 1U;
    uint32_t r2 = (h7 >> 5U) & 1U;
    uint32_t r3 = (h7 >> 4U) & 1U;
    uint32_t r4 = (h7 >> 3U) & 1U;
    uint32_t r5 = (h7 >> 2U) & 1U;
    uint32_t r6 = (h7 >> 1U) & 1U;
    uint32_t r7 = h7 & 1U;

    uint32_t s1       = r1 ^ r3 ^ r5 ^ r7;
    uint32_t s2       = r2 ^ r3 ^ r6 ^ r7;
    uint32_t s3       = r4 ^ r5 ^ r6 ^ r7;
    uint32_t syndrome = (s3 << 2U) | (s2 << 1U) | s1;

    uint32_t p_calc     = (uint32_t)ComputeParity7(h7);
    uint32_t parity_err = p_rx ^ p_calc;

    if ((syndrome == 0U) && (parity_err == 0U))
    {
        status = DATA_POOL_OK;
    }
    else if ((syndrome == 0U) && (parity_err != 0U))
    {
        /* Single-bit error in the overall parity bit itself */
        status = DATA_POOL_OK_CORRECTED;
    }
    else if ((syndrome != 0U) && (parity_err != 0U))
    {
        /* Single-bit error in positions 1..7; syndrome is 1..7 */
        if (syndrome <= 7U)
        {
            uint32_t shift = 7U - syndrome;
            h7 ^= (1U << shift);
            status = DATA_POOL_OK_CORRECTED;
        }
        else
        {
            status = DATA_POOL_ERR_CORRUPT;
        }
    }
    else
    {
        /* Double-bit error detected (syndrome != 0 and overall parity matches)
         */
        status = DATA_POOL_ERR_CORRUPT;
    }

    if (status != DATA_POOL_ERR_CORRUPT)
    {
        uint32_t d1 = (h7 >> 4U) & 1U;
        uint32_t d2 = (h7 >> 2U) & 1U;
        uint32_t d3 = (h7 >> 1U) & 1U;
        uint32_t d4 = h7 & 1U;

        *decoded_nibble =
            (uint8_t)(((d1 << 3U) | (d2 << 2U) | (d3 << 1U) | d4) & 0x0FU);
    }

    return status;
}

/* ========================================================================== */
/*                 Public Functions                                           */
/* ========================================================================== */

DataPool_StatusType DataPool_EccEncode(const uint8_t *data_in, size_t in_len,
                                       uint8_t *data_out, size_t out_len_max,
                                       size_t *actual_out_len)
{
    DataPool_StatusType status = DATA_POOL_OK;

    if ((data_in == NULL) || (data_out == NULL))
    {
        status = DATA_POOL_ERR_INVALID_ARG;
    }
    else
    {
        size_t req_len = in_len * 2U;

        if (out_len_max < req_len)
        {
            if (actual_out_len != NULL)
            {
                *actual_out_len = 0U;
            }
            status = DATA_POOL_ERR_INVALID_ARG;
        }
        else
        {
            size_t out_idx = 0U;
            size_t i;

            for (i = 0U; i < in_len; i += 1U)
            {
                uint8_t byte_val = data_in[i];
                uint8_t hi_nib = (uint8_t)(((uint32_t)byte_val >> 4U) & 0x0FU);
                uint8_t lo_nib = (uint8_t)((uint32_t)byte_val & 0x0FU);

                data_out[out_idx] = EncodeNibble(hi_nib);
                out_idx += 1U;
                data_out[out_idx] = EncodeNibble(lo_nib);
                out_idx += 1U;
            }

            if (actual_out_len != NULL)
            {
                *actual_out_len = req_len;
            }
        }
    }

    return status;
}

DataPool_StatusType DataPool_EccDecode(const uint8_t *data_in, size_t in_len,
                                       uint8_t *data_out, size_t out_len_max,
                                       size_t   *actual_out_len,
                                       uint32_t *total_corrected,
                                       uint32_t *total_uncorrectable)
{
    DataPool_StatusType status = DATA_POOL_OK;

    if ((data_in == NULL) || (data_out == NULL) || ((in_len % 2U) != 0U))
    {
        status = DATA_POOL_ERR_INVALID_ARG;
    }
    else
    {
        size_t req_len = in_len / 2U;

        if (out_len_max < req_len)
        {
            status = DATA_POOL_ERR_INVALID_ARG;
        }
        else
        {
            uint32_t corrected_count   = 0U;
            uint32_t uncorrectable_cnt = 0U;
            size_t   out_idx           = 0U;
            size_t   i;

            for (i = 0U; i < in_len; i += 2U)
            {
                uint8_t             nibble1 = 0U;
                uint8_t             nibble2 = 0U;
                DataPool_StatusType res1    = DecodeByte(data_in[i], &nibble1);
                DataPool_StatusType res2 =
                    DecodeByte(data_in[i + 1U], &nibble2);

                if (res1 == DATA_POOL_OK_CORRECTED)
                {
                    corrected_count += 1U;
                }
                else if (res1 == DATA_POOL_ERR_CORRUPT)
                {
                    uncorrectable_cnt += 1U;
                }
                else
                {
                    /* No error in high nibble */
                }

                if (res2 == DATA_POOL_OK_CORRECTED)
                {
                    corrected_count += 1U;
                }
                else if (res2 == DATA_POOL_ERR_CORRUPT)
                {
                    uncorrectable_cnt += 1U;
                }
                else
                {
                    /* No error in low nibble */
                }

                if ((res1 != DATA_POOL_ERR_CORRUPT) &&
                    (res2 != DATA_POOL_ERR_CORRUPT))
                {
                    uint32_t combined =
                        (((uint32_t)nibble1 << 4U) | (uint32_t)nibble2) & 0xFFU;
                    data_out[out_idx] = (uint8_t)combined;
                }
                out_idx += 1U;
            }

            if (actual_out_len != NULL)
            {
                *actual_out_len = req_len;
            }
            if (total_corrected != NULL)
            {
                *total_corrected = corrected_count;
            }
            if (total_uncorrectable != NULL)
            {
                *total_uncorrectable = uncorrectable_cnt;
            }

            if (uncorrectable_cnt > 0U)
            {
                status = DATA_POOL_ERR_CORRUPT;
            }
            else if (corrected_count > 0U)
            {
                status = DATA_POOL_OK_CORRECTED;
            }
            else
            {
                status = DATA_POOL_OK;
            }
        }
    }

    return status;
}
