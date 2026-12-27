/**
 * @file test_data_pool_mocks.h
 * @brief Controllable platform hook mocks for Data Pool Unity unit tests.
 *
 * Overrides the weak platform hooks declared in data_pool_core.h to provide
 * an in-memory NVM store, configurable mutex failure injection, and fault
 * event capture for host-based unit testing.
 *
 * @copyright Copyright (c) 2026
 */

#ifndef TEST_DATA_POOL_MOCKS_H
#define TEST_DATA_POOL_MOCKS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "data_pool_types.h"

#define MOCK_NVM_MAX_SLOTS    (8U)
#define MOCK_NVM_MAX_DATA_LEN (DATA_POOL_MAX_ITEM_SIZE * 2U)
#define MOCK_FAULT_LOG_CAP    (16U)

/**
 * @brief Reset all mock state (NVM storage, lock state, counters, fault log).
 */
void MockDataPool_Reset(void);

/* --- Lock mock controls --- */
void     MockDataPool_SetLockShouldFail(bool should_fail);
void     MockDataPool_SetLockFailOnCall(uint32_t call_index_1based);
uint32_t MockDataPool_GetLockCount(void);
uint32_t MockDataPool_GetUnlockCount(void);
int32_t  MockDataPool_GetLockDepth(void);

/* --- NVM mock controls --- */
void     MockDataPool_ClearNvm(void);
void     MockDataPool_SetNvmReadForceStatus(bool                enable,
                                            DataPool_StatusType status);
void     MockDataPool_SetNvmReadTruncateLen(bool enable, size_t forced_len);
void     MockDataPool_SetNvmWriteForceStatus(bool                enable,
                                             DataPool_StatusType status);
void     MockDataPool_SetNvmWriteFailOnKey(bool enable, uint32_t key);
uint32_t MockDataPool_GetNvmReadCount(void);
uint32_t MockDataPool_GetNvmWriteCount(void);

/**
 * @brief Direct access to stored NVM bytes for bit-flip fault injection.
 * @param[in]  key     NVM key to look up.
 * @param[out] out_len Optional pointer receiving stored byte length.
 * @return Pointer to mutable stored NVM buffer, or NULL if key not present.
 */
uint8_t *MockDataPool_GetNvmRawBuffer(uint32_t key, size_t *out_len);

/**
 * @brief Flip a single bit in a stored NVM slot (for ECC testing).
 * @return true if key existed and byte_idx was in range, false otherwise.
 */
bool MockDataPool_FlipNvmBit(uint32_t key, size_t byte_idx, uint8_t bit_pos);

/* --- Fault callback capture --- */
void     MockDataPool_ClearFaults(void);
uint32_t MockDataPool_GetFaultCount(void);
bool     MockDataPool_GetFaultAt(uint32_t index, DataPool_FaultEventType *out);

#endif /* TEST_DATA_POOL_MOCKS_H */
