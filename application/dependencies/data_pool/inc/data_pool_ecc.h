/**
 * @file data_pool_ecc.h
 * @brief Hamming(8,4) SECDED (Single-Error Correction, Double-Error Detection).
 */

#ifndef DATA_POOL_ECC_H
#define DATA_POOL_ECC_H

#include <stddef.h>
#include <stdint.h>

#include "data_pool_types.h"

#ifdef __cplusplus
extern "C"
{
#endif

    /**
     * @brief Encode a data buffer using Hamming(8,4) SECDED.
     *
     * Each input byte expands into two 8-bit codewords (one per 4-bit nibble).
     *
     * @param[in]  data_in        Pointer to raw payload bytes.
     * @param[in]  in_len         Number of raw bytes to encode.
     * @param[out] data_out       Destination buffer (must be >= 2 * in_len).
     * @param[in]  out_len_max    Capacity of data_out in bytes.
     * @param[out] actual_out_len Optional pointer receiving encoded byte count.
     * @return DATA_POOL_OK on success, DATA_POOL_ERR_INVALID_ARG on invalid
     * args.
     */
    DataPool_StatusType DataPool_EccEncode(const uint8_t *data_in,
                                           size_t in_len, uint8_t *data_out,
                                           size_t  out_len_max,
                                           size_t *actual_out_len);

    /**
     * @brief Decode a Hamming(8,4) SECDED encoded buffer.
     *
     * Corrects single-bit errors per nibble and detects double-bit errors.
     * On uncorrectable errors, data_out may contain partial/corrupt data and
     * DATA_POOL_ERR_CORRUPT is returned; callers must check the return status
     * before consuming data_out.
     *
     * @param[in]  data_in             Encoded codeword buffer (even byte
     * count).
     * @param[in]  in_len              Length of data_in in bytes.
     * @param[out] data_out            Destination buffer (>= in_len / 2 bytes).
     * @param[in]  out_len_max         Capacity of data_out in bytes.
     * @param[out] actual_out_len      Optional pointer receiving decoded bytes.
     * @param[out] total_corrected     Optional pointer receiving corrected
     * count.
     * @param[out] total_uncorrectable Optional pointer receiving corrupt count.
     * @return DATA_POOL_OK, DATA_POOL_OK_CORRECTED, DATA_POOL_ERR_CORRUPT, or
     *         DATA_POOL_ERR_INVALID_ARG.
     */
    DataPool_StatusType DataPool_EccDecode(const uint8_t *data_in,
                                           size_t in_len, uint8_t *data_out,
                                           size_t    out_len_max,
                                           size_t   *actual_out_len,
                                           uint32_t *total_corrected,
                                           uint32_t *total_uncorrectable);

#ifdef __cplusplus
}
#endif

#endif /* DATA_POOL_ECC_H */
