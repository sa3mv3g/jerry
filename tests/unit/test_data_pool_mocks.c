/**
 * @file test_data_pool_mocks.c
 * @brief Strong platform hook overrides for Data Pool Unity unit tests.
 *
 * @copyright Copyright (c) 2026
 */

#include "test_data_pool_mocks.h"

#include <string.h>

#include "data_pool_core.h"

typedef struct
{
    bool     used;
    uint32_t key;
    size_t   len;
    uint8_t  data[MOCK_NVM_MAX_DATA_LEN];
} MockNvmSlotType;

static struct
{
    /* Lock state */
    bool     lock_should_fail;
    uint32_t lock_fail_on_call; /* 1-based; 0 = disabled */
    uint32_t lock_attempts;
    uint32_t lock_count;
    uint32_t unlock_count;
    int32_t  lock_depth;

    /* NVM state */
    MockNvmSlotType     nvm_slots[MOCK_NVM_MAX_SLOTS];
    bool                nvm_read_force_enable;
    DataPool_StatusType nvm_read_force_status;
    bool                nvm_read_truncate_enable;
    size_t              nvm_read_truncate_len;
    bool                nvm_write_force_enable;
    DataPool_StatusType nvm_write_force_status;
    bool                nvm_write_fail_key_enable;
    uint32_t            nvm_write_fail_key;
    uint32_t            nvm_read_count;
    uint32_t            nvm_write_count;

    /* Fault log */
    DataPool_FaultEventType faults[MOCK_FAULT_LOG_CAP];
    uint32_t                fault_count;
} s_mock;

static MockNvmSlotType *FindNvmSlot(uint32_t key)
{
    size_t i;

    for (i = 0U; i < MOCK_NVM_MAX_SLOTS; i += 1U)
    {
        if (s_mock.nvm_slots[i].used && (s_mock.nvm_slots[i].key == key))
        {
            return &s_mock.nvm_slots[i];
        }
    }

    return NULL;
}

static MockNvmSlotType *AllocNvmSlot(uint32_t key)
{
    MockNvmSlotType *slot = FindNvmSlot(key);

    if (slot == NULL)
    {
        size_t i;

        for (i = 0U; i < MOCK_NVM_MAX_SLOTS; i += 1U)
        {
            if (!s_mock.nvm_slots[i].used)
            {
                slot       = &s_mock.nvm_slots[i];
                slot->used = true;
                slot->key  = key;
                slot->len  = 0U;
                break;
            }
        }
    }

    return slot;
}

void MockDataPool_Reset(void) { (void)memset(&s_mock, 0, sizeof(s_mock)); }

void MockDataPool_SetLockShouldFail(bool should_fail)
{
    s_mock.lock_should_fail  = should_fail;
    s_mock.lock_fail_on_call = 0U;
}

void MockDataPool_SetLockFailOnCall(uint32_t call_index_1based)
{
    s_mock.lock_should_fail  = false;
    s_mock.lock_fail_on_call = call_index_1based;
    s_mock.lock_attempts     = 0U;
}

uint32_t MockDataPool_GetLockCount(void) { return s_mock.lock_count; }

uint32_t MockDataPool_GetUnlockCount(void) { return s_mock.unlock_count; }

int32_t MockDataPool_GetLockDepth(void) { return s_mock.lock_depth; }

void MockDataPool_ClearNvm(void)
{
    (void)memset(s_mock.nvm_slots, 0, sizeof(s_mock.nvm_slots));
}

void MockDataPool_SetNvmReadForceStatus(bool enable, DataPool_StatusType status)
{
    s_mock.nvm_read_force_enable = enable;
    s_mock.nvm_read_force_status = status;
}

void MockDataPool_SetNvmReadTruncateLen(bool enable, size_t forced_len)
{
    s_mock.nvm_read_truncate_enable = enable;
    s_mock.nvm_read_truncate_len    = forced_len;
}

void MockDataPool_SetNvmWriteForceStatus(bool                enable,
                                         DataPool_StatusType status)
{
    s_mock.nvm_write_force_enable = enable;
    s_mock.nvm_write_force_status = status;
}

void MockDataPool_SetNvmWriteFailOnKey(bool enable, uint32_t key)
{
    s_mock.nvm_write_fail_key_enable = enable;
    s_mock.nvm_write_fail_key        = key;
}

uint32_t MockDataPool_GetNvmReadCount(void) { return s_mock.nvm_read_count; }

uint32_t MockDataPool_GetNvmWriteCount(void) { return s_mock.nvm_write_count; }

uint8_t *MockDataPool_GetNvmRawBuffer(uint32_t key, size_t *out_len)
{
    MockNvmSlotType *slot = FindNvmSlot(key);

    if (slot == NULL)
    {
        if (out_len != NULL)
        {
            *out_len = 0U;
        }
        return NULL;
    }

    if (out_len != NULL)
    {
        *out_len = slot->len;
    }

    return slot->data;
}

bool MockDataPool_FlipNvmBit(uint32_t key, size_t byte_idx, uint8_t bit_pos)
{
    size_t   len = 0U;
    uint8_t *buf = MockDataPool_GetNvmRawBuffer(key, &len);

    if ((buf == NULL) || (byte_idx >= len) || (bit_pos >= 8U))
    {
        return false;
    }

    buf[byte_idx] ^= (uint8_t)(1U << bit_pos);
    return true;
}

void MockDataPool_ClearFaults(void)
{
    s_mock.fault_count = 0U;
    (void)memset(s_mock.faults, 0, sizeof(s_mock.faults));
}

uint32_t MockDataPool_GetFaultCount(void) { return s_mock.fault_count; }

bool MockDataPool_GetFaultAt(uint32_t index, DataPool_FaultEventType *out)
{
    if ((out == NULL) || (index >= s_mock.fault_count) ||
        (index >= MOCK_FAULT_LOG_CAP))
    {
        return false;
    }

    *out = s_mock.faults[index];
    return true;
}

/* ========================================================================== */
/*                 Strong Overrides of Data Pool Platform Hooks               */
/* ========================================================================== */

bool DataPool_PlatformLock(void)
{
    s_mock.lock_attempts += 1U;

    if (s_mock.lock_should_fail)
    {
        return false;
    }

    if ((s_mock.lock_fail_on_call != 0U) &&
        (s_mock.lock_attempts == s_mock.lock_fail_on_call))
    {
        return false;
    }

    s_mock.lock_count += 1U;
    s_mock.lock_depth += 1;
    return true;
}

void DataPool_PlatformUnlock(void)
{
    s_mock.unlock_count += 1U;
    s_mock.lock_depth -= 1;
}

DataPool_StatusType DataPool_PlatformNvmRead(uint32_t key, void *buf,
                                             size_t len, size_t *out_len)
{
    MockNvmSlotType *slot = NULL;

    s_mock.nvm_read_count += 1U;

    if (s_mock.nvm_read_force_enable)
    {
        if (out_len != NULL)
        {
            *out_len = 0U;
        }
        return s_mock.nvm_read_force_status;
    }

    slot = FindNvmSlot(key);
    if (slot == NULL)
    {
        if (out_len != NULL)
        {
            *out_len = 0U;
        }
        return DATA_POOL_ERR_NOT_FOUND;
    }

    if (s_mock.nvm_read_truncate_enable)
    {
        size_t copy_len = (s_mock.nvm_read_truncate_len < len)
                              ? s_mock.nvm_read_truncate_len
                              : len;
        if (copy_len > slot->len)
        {
            copy_len = slot->len;
        }
        if ((buf != NULL) && (copy_len > 0U))
        {
            (void)memcpy(buf, slot->data, copy_len);
        }
        if (out_len != NULL)
        {
            *out_len = s_mock.nvm_read_truncate_len;
        }
        return DATA_POOL_OK;
    }

    if (slot->len > len)
    {
        if (out_len != NULL)
        {
            *out_len = 0U;
        }
        return DATA_POOL_ERR_NVM_IO;
    }

    if ((buf != NULL) && (slot->len > 0U))
    {
        (void)memcpy(buf, slot->data, slot->len);
    }
    if (out_len != NULL)
    {
        *out_len = slot->len;
    }

    return DATA_POOL_OK;
}

DataPool_StatusType DataPool_PlatformNvmWrite(uint32_t key, const void *buf,
                                              size_t len)
{
    MockNvmSlotType *slot = NULL;

    s_mock.nvm_write_count += 1U;

    if (s_mock.nvm_write_force_enable)
    {
        return s_mock.nvm_write_force_status;
    }

    if (s_mock.nvm_write_fail_key_enable && (key == s_mock.nvm_write_fail_key))
    {
        return DATA_POOL_ERR_NVM_IO;
    }

    if ((buf == NULL) || (len > MOCK_NVM_MAX_DATA_LEN))
    {
        return DATA_POOL_ERR_NVM_IO;
    }

    slot = AllocNvmSlot(key);
    if (slot == NULL)
    {
        return DATA_POOL_ERR_NVM_IO;
    }

    (void)memcpy(slot->data, buf, len);
    slot->len = len;
    return DATA_POOL_OK;
}

void DataPool_PlatformOnFault(const DataPool_FaultEventType *event)
{
    if ((event != NULL) && (s_mock.fault_count < MOCK_FAULT_LOG_CAP))
    {
        s_mock.faults[s_mock.fault_count] = *event;
    }
    s_mock.fault_count += 1U;
}
