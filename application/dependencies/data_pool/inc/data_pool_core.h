/**
 * @file data_pool_core.h
 * @brief Core Data Pool API and weak platform hook declarations.
 */

#ifndef DATA_POOL_CORE_H
#define DATA_POOL_CORE_H

#include "data_pool_types.h"

#ifdef __cplusplus
extern "C"
{
#endif

    /* Lifecycle */
    const DataPool_ConfigType *DataPool_GetDefaultConfig(void);

    DataPool_StatusType DataPool_Init(DataPool_CtxType          *ctx,
                                      const DataPool_ConfigType *cfg);

    /* Core Read / Write (thread context) */
    DataPool_StatusType DataPool_Read(DataPool_CtxType *ctx, DataPool_IdType id,
                                      void *out_buf, size_t buf_size);

    DataPool_StatusType DataPool_Write(DataPool_CtxType *ctx,
                                       DataPool_IdType id, const void *in_buf,
                                       size_t buf_size);

    /* Explicit Persistence & Recovery (thread context) */
    DataPool_StatusType DataPool_Save(DataPool_CtxType *ctx,
                                      DataPool_IdType   id);

    DataPool_StatusType DataPool_SaveAllDirty(DataPool_CtxType *ctx);

    DataPool_StatusType DataPool_ReloadFromNvm(DataPool_CtxType *ctx,
                                               DataPool_IdType   id);

    DataPool_StatusType DataPool_ResetToDefault(DataPool_CtxType *ctx,
                                                DataPool_IdType   id);

    /* Health & Diagnostics */
    DataPool_StatusType DataPool_GetHealth(const DataPool_CtxType *ctx,
                                           DataPool_IdType         id,
                                           DataPool_HealthType    *out_health);

    DataPool_StatusType DataPool_GetStats(const DataPool_CtxType *ctx,
                                          DataPool_StatsType     *out_stats);

    /* Hardware ECC Hook (ISR-safe, lock-free) */
    DataPool_StatusType DataPool_ReportHwEccError(
        DataPool_CtxType *ctx, const DataPool_HwEccEventType *event);

    /* Weak platform hook declarations (override with strong definitions) */
    bool                DataPool_PlatformLock(void);
    void                DataPool_PlatformUnlock(void);
    DataPool_StatusType DataPool_PlatformNvmRead(uint32_t key, void *buf,
                                                 size_t len, size_t *out_len);
    DataPool_StatusType DataPool_PlatformNvmWrite(uint32_t key, const void *buf,
                                                  size_t len);
    void DataPool_PlatformOnFault(const DataPool_FaultEventType *event);

#ifdef __cplusplus
}
#endif

#endif /* DATA_POOL_CORE_H */
