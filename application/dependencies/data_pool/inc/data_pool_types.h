/**
 * @file data_pool_types.h
 * @brief Central Data Pool public type definitions.
 */

#ifndef DATA_POOL_TYPES_H
#define DATA_POOL_TYPES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "data_pool_config.h"
#include "data_pool_items.h"

#ifdef __cplusplus
extern "C"
{
#endif

    /**
     * @brief Status codes returned by Data Pool APIs.
     */
    typedef enum
    {
        DATA_POOL_OK = 0,
        DATA_POOL_OK_CORRECTED,
        DATA_POOL_ERR_INVALID_ARG,
        DATA_POOL_ERR_NOT_INIT,
        DATA_POOL_ERR_OUT_OF_RANGE,
        DATA_POOL_ERR_CORRUPT,
        DATA_POOL_ERR_LOCK_FAILED,
        DATA_POOL_ERR_NVM_IO,
        DATA_POOL_ERR_NOT_FOUND,
        DATA_POOL_ERR_NOT_PERSISTENT,
        DATA_POOL_ERR_NOT_IN_POOL
    } DataPool_StatusType;

    /**
     * @brief Per-item RAM integrity protection policy.
     */
    typedef enum
    {
        DATA_POOL_PROT_NONE = 0,
        DATA_POOL_PROT_SW_ECC,
        DATA_POOL_PROT_HW_ECC
    } DataPool_ProtectionType;

    /**
     * @brief Volatile health status of a Data Item.
     */
    typedef enum
    {
        DATA_POOL_HEALTH_OK = 0,
        DATA_POOL_HEALTH_CORRECTED,
        DATA_POOL_HEALTH_CORRUPT,
        DATA_POOL_HEALTH_DEFAULT
    } DataPool_HealthType;

    /**
     * @brief Supported Data Item payload types.
     */
    typedef enum
    {
        DATA_POOL_TYPE_BOOL = 0,
        DATA_POOL_TYPE_UINT8,
        DATA_POOL_TYPE_INT8,
        DATA_POOL_TYPE_UINT16,
        DATA_POOL_TYPE_INT16,
        DATA_POOL_TYPE_UINT32,
        DATA_POOL_TYPE_INT32,
        DATA_POOL_TYPE_FLOAT32,
        DATA_POOL_TYPE_BYTES
    } DataPool_DataTypeType;

    /**
     * @brief Memory domain for hardware ECC interrupt reporting.
     */
    typedef enum
    {
        DATA_POOL_MEM_RAM = 0,
        DATA_POOL_MEM_NVM
    } DataPool_MemSourceType;

    /**
     * @brief Hardware ECC error severity.
     */
    typedef enum
    {
        DATA_POOL_ECC_SINGLE_BIT = 0,
        DATA_POOL_ECC_DOUBLE_BIT
    } DataPool_EccSeverityType;

    /**
     * @brief Hardware ECC event passed from ISR to DataPool_ReportHwEccError().
     */
    typedef struct
    {
        DataPool_MemSourceType   source;
        DataPool_EccSeverityType severity;
        uintptr_t                fault_addr;
        bool                     has_addr;
    } DataPool_HwEccEventType;

    /**
     * @brief Fault event emitted to DataPool_PlatformOnFault().
     */
    typedef struct
    {
        DataPool_IdType          id;
        DataPool_MemSourceType   source;
        DataPool_EccSeverityType severity;
        DataPool_StatusType      status;
    } DataPool_FaultEventType;

    /**
     * @brief Pool-wide ECC and NVM error counters.
     */
    typedef struct
    {
        uint32_t sw_ecc_corrected;
        uint32_t sw_ecc_uncorrectable;
        uint32_t hw_ecc_single_bit;
        uint32_t hw_ecc_double_bit;
        uint32_t nvm_errors;
    } DataPool_StatsType;

    /**
     * @brief Compile-time numeric bounds for a Data Item.
     */
    typedef struct
    {
        bool     has_bounds;
        int64_t  min_i64;
        int64_t  max_i64;
        uint64_t min_u64;
        uint64_t max_u64;
        float    min_f32;
        float    max_f32;
    } DataPool_BoundsType;

    /**
     * @brief Immutable descriptor entry for a compile-time Data Item.
     */
    typedef struct
    {
        DataPool_IdType         id;
        DataPool_DataTypeType   data_type;
        size_t                  size_bytes;
        size_t                  ram_size_bytes;
        DataPool_ProtectionType protection_class;
        bool                    persistent;
        uint32_t                nvm_key;
        uint8_t                *ram_ptr;
        const uint8_t          *default_ptr;
        DataPool_BoundsType     bounds;
    } DataPool_ItemDescType;

    /**
     * @brief Pool configuration passed to DataPool_Init().
     */
    typedef struct
    {
        const DataPool_ItemDescType *descriptors;
        size_t                       descriptor_count;
    } DataPool_ConfigType;

    /**
     * @brief Statically allocated runtime context for a Data Pool instance.
     */
    typedef struct DataPool_Ctx
    {
        bool                         initialized;
        const DataPool_ItemDescType *descriptors;
        size_t                       descriptor_count;
        DataPool_HealthType          health_status[DATA_POOL_ID_MAX];
        volatile uint8_t             hw_fault_flags[DATA_POOL_ID_MAX];
        bool                         dirty_flags[DATA_POOL_ID_MAX];
        bool                         needs_nvm_scrub[DATA_POOL_ID_MAX];
        uint32_t                     sw_ecc_corrected;
        uint32_t                     sw_ecc_uncorrectable;
        volatile uint32_t            hw_ecc_single_bit;
        volatile uint32_t            hw_ecc_double_bit;
        uint32_t                     nvm_errors;
    } DataPool_CtxType;

#ifdef __cplusplus
}
#endif

#endif /* DATA_POOL_TYPES_H */
