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

    /**
     * @brief Get pointer to the default Data Pool configuration.
     * @return Pointer to default configuration structure.
     */
    const DataPool_ConfigType *DataPool_GetDefaultConfig(void);

    /**
     * @brief Initialize the Data Pool context with the given configuration.
     * @param[out] ctx Pointer to Data Pool context.
     * @param[in]  cfg Pointer to configuration structure.
     * @return DATA_POOL_OK on success, or error code on failure.
     */
    DataPool_StatusType DataPool_Init(DataPool_CtxType          *ctx,
                                      const DataPool_ConfigType *cfg);

    /* Core Read / Write (thread context) */

    /**
     * @brief Read a data item from the Data Pool.
     * @param[in]  ctx      Pointer to Data Pool context.
     * @param[in]  id       Data item identifier.
     * @param[out] out_buf  Destination buffer to copy data into.
     * @param[in]  buf_size Size of destination buffer in bytes.
     * @return DATA_POOL_OK, DATA_POOL_OK_CORRECTED, or error code.
     */
    DataPool_StatusType DataPool_Read(DataPool_CtxType *ctx, DataPool_IdType id,
                                      void *out_buf, size_t buf_size);

    /**
     * @brief Write a data item to the Data Pool.
     * @param[in] ctx    Pointer to Data Pool context.
     * @param[in] id     Data item identifier.
     * @param[in] in_buf Source buffer containing data to write.
     * @param[in] buf_size Size of source buffer in bytes.
     * @return DATA_POOL_OK on success, or error code on failure.
     */
    DataPool_StatusType DataPool_Write(DataPool_CtxType *ctx,
                                       DataPool_IdType id, const void *in_buf,
                                       size_t buf_size);

    /* Explicit Persistence & Recovery (thread context) */

    /**
     * @brief Save a specific data item to NVM.
     * @param[in] ctx Pointer to Data Pool context.
     * @param[in] id  Data item identifier.
     * @return DATA_POOL_OK on success, or error code on failure.
     */
    DataPool_StatusType DataPool_Save(DataPool_CtxType *ctx,
                                      DataPool_IdType   id);

    /**
     * @brief Save all dirty data items to NVM.
     * @param[in] ctx Pointer to Data Pool context.
     * @return DATA_POOL_OK on success, or error code on failure.
     */
    DataPool_StatusType DataPool_SaveAllDirty(DataPool_CtxType *ctx);

    /**
     * @brief Reload a data item from NVM into the Data Pool.
     * @param[in] ctx Pointer to Data Pool context.
     * @param[in] id  Data item identifier.
     * @return DATA_POOL_OK on success, or error code on failure.
     */
    DataPool_StatusType DataPool_ReloadFromNvm(DataPool_CtxType *ctx,
                                               DataPool_IdType   id);

    /**
     * @brief Reset a data item to its default value.
     * @param[in] ctx Pointer to Data Pool context.
     * @param[in] id  Data item identifier.
     * @return DATA_POOL_OK on success, or error code on failure.
     */
    DataPool_StatusType DataPool_ResetToDefault(DataPool_CtxType *ctx,
                                                DataPool_IdType   id);

    /* Health & Diagnostics */

    /**
     * @brief Get the health status of a specific data item.
     * @param[in]  ctx       Pointer to Data Pool context.
     * @param[in]  id        Data item identifier.
     * @param[out] out_health Pointer to store health status.
     * @return DATA_POOL_OK on success, or error code on failure.
     */
    DataPool_StatusType DataPool_GetHealth(const DataPool_CtxType *ctx,
                                           DataPool_IdType         id,
                                           DataPool_HealthType    *out_health);

    /**
     * @brief Get overall Data Pool runtime statistics.
     * @param[in]  ctx       Pointer to Data Pool context.
     * @param[out] out_stats Pointer to store statistics structure.
     * @return DATA_POOL_OK on success, or error code on failure.
     */
    DataPool_StatusType DataPool_GetStats(const DataPool_CtxType *ctx,
                                          DataPool_StatsType     *out_stats);

    /* Hardware ECC Hook (ISR-safe, lock-free) */

    /**
     * @brief Report a hardware ECC error from interrupt context.
     * @param[in] ctx   Pointer to Data Pool context.
     * @param[in] event Pointer to HW ECC event details.
     * @return DATA_POOL_OK on success, or error code on failure.
     */
    DataPool_StatusType DataPool_ReportHwEccError(
        DataPool_CtxType *ctx, const DataPool_HwEccEventType *event);

    /* Weak platform hook declarations (override with strong definitions) */

    /**
     * @brief Acquire platform thread mutex lock.
     * @return true on success, false on failure.
     */
    bool DataPool_PlatformLock(void);

    /**
     * @brief Release platform thread mutex lock.
     */
    void DataPool_PlatformUnlock(void);

    /**
     * @brief Read data block from NVM storage.
     * @param[in]  key     NVM storage key/address.
     * @param[out] buf     Destination buffer.
     * @param[in]  len     Number of bytes to read.
     * @param[out] out_len Actual bytes read.
     * @return DATA_POOL_OK on success, or error code on failure.
     */
    DataPool_StatusType DataPool_PlatformNvmRead(uint32_t key, void *buf,
                                                 size_t len, size_t *out_len);

    /**
     * @brief Write data block to NVM storage.
     * @param[in] key Source key/address.
     * @param[in] buf Source buffer.
     * @param[in] len Number of bytes to write.
     * @return DATA_POOL_OK on success, or error code on failure.
     */
    DataPool_StatusType DataPool_PlatformNvmWrite(uint32_t key, const void *buf,
                                                  size_t len);

    /**
     * @brief Callback invoked when a critical platform or data fault occurs.
     * @param[in] event Pointer to fault event details.
     */
    void DataPool_PlatformOnFault(const DataPool_FaultEventType *event);

#ifdef __cplusplus
}
#endif

#endif /* DATA_POOL_CORE_H */
