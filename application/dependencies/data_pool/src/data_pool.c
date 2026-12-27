/**
 * @file data_pool.c
 * @brief Central Data Pool Engine Implementation.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "data_pool_core.h"
#include "data_pool_ecc.h"

/* ========================================================================== */
/*                 Private Function Prototypes                                */
/* ========================================================================== */

static const DataPool_ItemDescType *GetItemDesc(const DataPool_CtxType *ctx,
                                                DataPool_IdType         id);
static void EmitFault(DataPool_IdType id, DataPool_MemSourceType source,
                      DataPool_EccSeverityType severity,
                      DataPool_StatusType      status);
static DataPool_StatusType ValidateWritePayload(
    const DataPool_ItemDescType *desc, const void *in_buf, size_t buf_size);
static DataPool_StatusType WriteRawToRam(const DataPool_ItemDescType *desc,
                                         const void                  *raw_buf);
static DataPool_StatusType ReadRawFromRam(DataPool_CtxType            *ctx,
                                          const DataPool_ItemDescType *desc,
                                          void                        *raw_buf);
static DataPool_StatusType LoadFromNvmIntoRam(
    DataPool_CtxType *ctx, const DataPool_ItemDescType *desc);

/* ========================================================================== */
/*                 Weak Platform Hook Definitions                             */
/* ========================================================================== */

DATA_POOL_WEAK bool DataPool_PlatformLock(void) { return true; }

DATA_POOL_WEAK void DataPool_PlatformUnlock(void) {}

DATA_POOL_WEAK DataPool_StatusType DataPool_PlatformNvmRead(uint32_t key,
                                                            void    *buf,
                                                            size_t   len,
                                                            size_t  *out_len)
{
    (void)key;
    (void)buf;
    (void)len;
    if (out_len != NULL)
    {
        *out_len = 0U;
    }
    return DATA_POOL_ERR_NOT_FOUND;
}

DATA_POOL_WEAK DataPool_StatusType DataPool_PlatformNvmWrite(uint32_t    key,
                                                             const void *buf,
                                                             size_t      len)
{
    (void)key;
    (void)buf;
    (void)len;
    return DATA_POOL_ERR_NVM_IO;
}

DATA_POOL_WEAK void DataPool_PlatformOnFault(
    const DataPool_FaultEventType *event)
{
    (void)event;
}

/* ========================================================================== */
/*                 Private Helper Functions                                   */
/* ========================================================================== */

static const DataPool_ItemDescType *GetItemDesc(const DataPool_CtxType *ctx,
                                                DataPool_IdType         id)
{
    const DataPool_ItemDescType *desc   = NULL;
    uint32_t                     raw_id = (uint32_t)id;

    if ((ctx != NULL) && (ctx->descriptors != NULL))
    {
        uint32_t max_cnt = (uint32_t)ctx->descriptor_count;
        if (raw_id < max_cnt)
        {
            desc = &ctx->descriptors[(size_t)raw_id];
        }
    }

    return desc;
}

static void EmitFault(DataPool_IdType id, DataPool_MemSourceType source,
                      DataPool_EccSeverityType severity,
                      DataPool_StatusType      status)
{
    DataPool_FaultEventType ev;

    ev.id       = id;
    ev.source   = source;
    ev.severity = severity;
    ev.status   = status;
    DataPool_PlatformOnFault(&ev);
}

/**
 * @brief Non-finite check for IEEE-754 doubles via exponent bit-mask.
 *
 * Replaces <math.h> isfinite(): a double is non-finite (NaN or +/-Inf) when
 * all 11 exponent bits are set, i.e. (bits & 0x7FF0000000000000) ==
 * 0x7FF0000000000000. Avoids pulling in libm on the target.
 */
static bool DoubleIsNonFinite(double value)
{
    uint64_t bits = 0ULL;

    (void)memcpy(&bits, &value, sizeof(bits));
    return ((bits & 0x7FF0000000000000ULL) == 0x7FF0000000000000ULL);
}

static DataPool_StatusType ValidateWritePayload(
    const DataPool_ItemDescType *desc, const void *in_buf, size_t buf_size)
{
    DataPool_StatusType status = DATA_POOL_OK;

    if ((desc == NULL) || (in_buf == NULL) || (buf_size != desc->size_bytes))
    {
        status = DATA_POOL_ERR_INVALID_ARG;
    }
    else if (desc->data_type == DATA_POOL_TYPE_FLOAT32)
    {
        float fval = 0.0F;

        (void)memcpy(&fval, in_buf, sizeof(float));
        if (DoubleIsNonFinite((double)fval))
        {
            status = DATA_POOL_ERR_OUT_OF_RANGE;
        }
        else if ((desc->bounds.has_bounds) && ((fval < desc->bounds.min_f32) ||
                                               (fval > desc->bounds.max_f32)))
        {
            status = DATA_POOL_ERR_OUT_OF_RANGE;
        }
        else
        {
            status = DATA_POOL_OK;
        }
    }
    else if (desc->bounds.has_bounds)
    {
        switch (desc->data_type)
        {
            case DATA_POOL_TYPE_INT8:
            {
                int8_t  v8  = 0;
                int64_t v64 = 0;
                (void)memcpy(&v8, in_buf, sizeof(int8_t));
                v64 = (int64_t)v8;
                if ((v64 < desc->bounds.min_i64) ||
                    (v64 > desc->bounds.max_i64))
                {
                    status = DATA_POOL_ERR_OUT_OF_RANGE;
                }
                break;
            }
            case DATA_POOL_TYPE_INT16:
            {
                int16_t v16 = 0;
                int64_t v64 = 0;
                (void)memcpy(&v16, in_buf, sizeof(int16_t));
                v64 = (int64_t)v16;
                if ((v64 < desc->bounds.min_i64) ||
                    (v64 > desc->bounds.max_i64))
                {
                    status = DATA_POOL_ERR_OUT_OF_RANGE;
                }
                break;
            }
            case DATA_POOL_TYPE_INT32:
            {
                int32_t v32 = 0;
                int64_t v64 = 0;
                (void)memcpy(&v32, in_buf, sizeof(int32_t));
                v64 = (int64_t)v32;
                if ((v64 < desc->bounds.min_i64) ||
                    (v64 > desc->bounds.max_i64))
                {
                    status = DATA_POOL_ERR_OUT_OF_RANGE;
                }
                break;
            }
            case DATA_POOL_TYPE_UINT8:
            {
                uint8_t  u8  = 0U;
                uint64_t u64 = 0ULL;
                (void)memcpy(&u8, in_buf, sizeof(uint8_t));
                u64 = (uint64_t)u8;
                if ((u64 < desc->bounds.min_u64) ||
                    (u64 > desc->bounds.max_u64))
                {
                    status = DATA_POOL_ERR_OUT_OF_RANGE;
                }
                break;
            }
            case DATA_POOL_TYPE_UINT16:
            {
                uint16_t u16 = 0U;
                uint64_t u64 = 0ULL;
                (void)memcpy(&u16, in_buf, sizeof(uint16_t));
                u64 = (uint64_t)u16;
                if ((u64 < desc->bounds.min_u64) ||
                    (u64 > desc->bounds.max_u64))
                {
                    status = DATA_POOL_ERR_OUT_OF_RANGE;
                }
                break;
            }
            case DATA_POOL_TYPE_UINT32:
            {
                uint32_t u32 = 0U;
                uint64_t u64 = 0ULL;
                (void)memcpy(&u32, in_buf, sizeof(uint32_t));
                u64 = (uint64_t)u32;
                if ((u64 < desc->bounds.min_u64) ||
                    (u64 > desc->bounds.max_u64))
                {
                    status = DATA_POOL_ERR_OUT_OF_RANGE;
                }
                break;
            }
            default:
                status = DATA_POOL_ERR_INVALID_ARG;
                break;
        }
    }
    else
    {
        status = DATA_POOL_OK;
    }

    return status;
}

static DataPool_StatusType WriteRawToRam(const DataPool_ItemDescType *desc,
                                         const void                  *raw_buf)
{
    DataPool_StatusType status = DATA_POOL_OK;

    if (desc->protection_class == DATA_POOL_PROT_SW_ECC)
    {
        uint8_t raw_tmp[DATA_POOL_MAX_ITEM_SIZE];

        (void)memcpy(raw_tmp, raw_buf, desc->size_bytes);
        status = DataPool_EccEncode(raw_tmp, desc->size_bytes, desc->ram_ptr,
                                    desc->ram_size_bytes, NULL);
    }
    else
    {
        (void)memcpy(desc->ram_ptr, raw_buf, desc->size_bytes);
    }

    return status;
}

static DataPool_StatusType ReadRawFromRam(DataPool_CtxType            *ctx,
                                          const DataPool_ItemDescType *desc,
                                          void                        *raw_buf)
{
    DataPool_StatusType status = DATA_POOL_OK;
    size_t              idx    = (size_t)((uint32_t)desc->id);

    if (desc->protection_class == DATA_POOL_PROT_SW_ECC)
    {
        uint8_t  raw_tmp[DATA_POOL_MAX_ITEM_SIZE];
        uint32_t corr   = 0U;
        uint32_t uncorr = 0U;

        status =
            DataPool_EccDecode(desc->ram_ptr, desc->ram_size_bytes, raw_tmp,
                               desc->size_bytes, NULL, &corr, &uncorr);
        if (status == DATA_POOL_OK_CORRECTED)
        {
            ctx->sw_ecc_corrected += corr;
            /* Auto-scrub repaired codeword back to RAM immediately */
            (void)DataPool_EccEncode(raw_tmp, desc->size_bytes, desc->ram_ptr,
                                     desc->ram_size_bytes, NULL);
            (void)memcpy(raw_buf, raw_tmp, desc->size_bytes);
            EmitFault(desc->id, DATA_POOL_MEM_RAM, DATA_POOL_ECC_SINGLE_BIT,
                      DATA_POOL_OK_CORRECTED);
        }
        else if (status == DATA_POOL_ERR_CORRUPT)
        {
            ctx->sw_ecc_uncorrectable += uncorr;
            ctx->health_status[idx] = DATA_POOL_HEALTH_CORRUPT;
            EmitFault(desc->id, DATA_POOL_MEM_RAM, DATA_POOL_ECC_DOUBLE_BIT,
                      DATA_POOL_ERR_CORRUPT);
        }
        else if (status == DATA_POOL_OK)
        {
            (void)memcpy(raw_buf, raw_tmp, desc->size_bytes);
        }
        else
        {
            /* Unreachable invalid arg */
        }
    }
    else if (desc->protection_class == DATA_POOL_PROT_HW_ECC)
    {
        uint8_t raw_tmp[DATA_POOL_MAX_ITEM_SIZE];

        (void)memcpy(raw_tmp, desc->ram_ptr, desc->size_bytes);
        /*
         * A hardware double-bit ECC fault may fire its ISR during the read
         * above. Re-check hw_fault_flags before exposing raw_tmp so the very
         * first read fails closed and leaves raw_buf untouched.
         */
        if (ctx->hw_fault_flags[idx] != 0U)
        {
            ctx->health_status[idx] = DATA_POOL_HEALTH_CORRUPT;
            status                  = DATA_POOL_ERR_CORRUPT;
        }
        else
        {
            (void)memcpy(raw_buf, raw_tmp, desc->size_bytes);
        }
    }
    else
    {
        (void)memcpy(raw_buf, desc->ram_ptr, desc->size_bytes);
    }

    return status;
}

static DataPool_StatusType LoadFromNvmIntoRam(DataPool_CtxType            *ctx,
                                              const DataPool_ItemDescType *desc)
{
    DataPool_StatusType status = DATA_POOL_OK;
    uint8_t             nvm_buf[DATA_POOL_MAX_ITEM_SIZE * 2U];
    uint8_t             raw_tmp[DATA_POOL_MAX_ITEM_SIZE];
    size_t              idx          = (size_t)((uint32_t)desc->id);
    size_t              expected_len = (DATA_POOL_NVM_HAS_HW_ECC != 0)
                                           ? desc->size_bytes
                                           : (desc->size_bytes * 2U);
    size_t              actual_len   = 0U;

    DataPool_StatusType nvm_status = DataPool_PlatformNvmRead(
        desc->nvm_key, nvm_buf, expected_len, &actual_len);

    if (nvm_status == DATA_POOL_ERR_NOT_FOUND)
    {
        status = WriteRawToRam(desc, desc->default_ptr);
        if (status == DATA_POOL_OK)
        {
            ctx->health_status[idx]   = DATA_POOL_HEALTH_DEFAULT;
            ctx->hw_fault_flags[idx]  = 0U;
            ctx->dirty_flags[idx]     = false;
            ctx->needs_nvm_scrub[idx] = false;
        }
    }
    else if ((nvm_status != DATA_POOL_OK) || (actual_len != expected_len))
    {
        ctx->nvm_errors += 1U;
        ctx->health_status[idx] = DATA_POOL_HEALTH_CORRUPT;
        status                  = DATA_POOL_ERR_CORRUPT;
        EmitFault(desc->id, DATA_POOL_MEM_NVM, DATA_POOL_ECC_DOUBLE_BIT,
                  DATA_POOL_ERR_CORRUPT);
    }
    else if (DATA_POOL_NVM_HAS_HW_ECC == 0)
    {
        uint32_t            corr   = 0U;
        uint32_t            uncorr = 0U;
        DataPool_StatusType dec_st =
            DataPool_EccDecode(nvm_buf, expected_len, raw_tmp, desc->size_bytes,
                               NULL, &corr, &uncorr);

        if (dec_st == DATA_POOL_ERR_CORRUPT)
        {
            ctx->sw_ecc_uncorrectable += uncorr;
            ctx->health_status[idx] = DATA_POOL_HEALTH_CORRUPT;
            status                  = DATA_POOL_ERR_CORRUPT;
            EmitFault(desc->id, DATA_POOL_MEM_NVM, DATA_POOL_ECC_DOUBLE_BIT,
                      DATA_POOL_ERR_CORRUPT);
        }
        else
        {
            status = WriteRawToRam(desc, raw_tmp);
            if (status == DATA_POOL_OK)
            {
                ctx->hw_fault_flags[idx] = 0U;
                ctx->dirty_flags[idx]    = false;
                if (dec_st == DATA_POOL_OK_CORRECTED)
                {
                    ctx->sw_ecc_corrected += corr;
                    ctx->health_status[idx]   = DATA_POOL_HEALTH_CORRECTED;
                    ctx->needs_nvm_scrub[idx] = true;
                    EmitFault(desc->id, DATA_POOL_MEM_NVM,
                              DATA_POOL_ECC_SINGLE_BIT, DATA_POOL_OK_CORRECTED);
                }
                else
                {
                    ctx->health_status[idx]   = DATA_POOL_HEALTH_OK;
                    ctx->needs_nvm_scrub[idx] = false;
                }
            }
        }
    }
    else
    {
        status = WriteRawToRam(desc, nvm_buf);
        if (status == DATA_POOL_OK)
        {
            ctx->health_status[idx]   = DATA_POOL_HEALTH_OK;
            ctx->hw_fault_flags[idx]  = 0U;
            ctx->dirty_flags[idx]     = false;
            ctx->needs_nvm_scrub[idx] = false;
        }
    }

    return status;
}

/* ========================================================================== */
/*                 Public API Functions                                       */
/* ========================================================================== */

DataPool_StatusType DataPool_Init(DataPool_CtxType          *ctx,
                                  const DataPool_ConfigType *cfg)
{
    DataPool_StatusType status = DATA_POOL_OK;

    if ((ctx == NULL) || (cfg == NULL) || (cfg->descriptors == NULL) ||
        (cfg->descriptor_count == 0U) ||
        (cfg->descriptor_count > (size_t)DATA_POOL_ID_MAX))
    {
        status = DATA_POOL_ERR_INVALID_ARG;
    }
    else
    {
        size_t i;

        for (i = 0U; i < cfg->descriptor_count; i += 1U)
        {
            const DataPool_ItemDescType *d = &cfg->descriptors[i];
            size_t min_ram = (d->protection_class == DATA_POOL_PROT_SW_ECC)
                                 ? (d->size_bytes * 2U)
                                 : d->size_bytes;

            if (((size_t)((uint32_t)d->id) != i) || (d->size_bytes == 0U) ||
                (d->size_bytes > DATA_POOL_MAX_ITEM_SIZE) ||
                (d->ram_ptr == NULL) || (d->default_ptr == NULL) ||
                (d->ram_size_bytes < min_ram))
            {
                status = DATA_POOL_ERR_INVALID_ARG;
                break;
            }
        }

        if (status == DATA_POOL_OK)
        {
            if (!DataPool_PlatformLock())
            {
                status = DATA_POOL_ERR_LOCK_FAILED;
            }
            else
            {
                (void)memset(ctx, 0, sizeof(*ctx));
                ctx->descriptors      = cfg->descriptors;
                ctx->descriptor_count = cfg->descriptor_count;

                for (i = 0U; i < ctx->descriptor_count; i += 1U)
                {
                    const DataPool_ItemDescType *d = &ctx->descriptors[i];

                    if (d->persistent)
                    {
                        /* Corrupt NVM marks item CORRUPT; Init keeps pool up */
                        (void)LoadFromNvmIntoRam(ctx, d);
                    }
                    else
                    {
                        (void)WriteRawToRam(d, d->default_ptr);
                        ctx->health_status[i] = DATA_POOL_HEALTH_DEFAULT;
                    }
                }

                ctx->initialized = true;
                DataPool_PlatformUnlock();
            }
        }
    }

    return status;
}

DataPool_StatusType DataPool_Read(DataPool_CtxType *ctx, DataPool_IdType id,
                                  void *out_buf, size_t buf_size)
{
    DataPool_StatusType          status = DATA_POOL_OK;
    const DataPool_ItemDescType *desc   = NULL;

    if (ctx == NULL)
    {
        status = DATA_POOL_ERR_INVALID_ARG;
    }
    else if (!ctx->initialized)
    {
        status = DATA_POOL_ERR_NOT_INIT;
    }
    else
    {
        desc = GetItemDesc(ctx, id);
        if ((desc == NULL) || (out_buf == NULL) ||
            (buf_size != desc->size_bytes))
        {
            status = DATA_POOL_ERR_INVALID_ARG;
        }
        else if (!DataPool_PlatformLock())
        {
            status = DATA_POOL_ERR_LOCK_FAILED;
        }
        else
        {
            size_t idx = (size_t)((uint32_t)id);

            if ((ctx->health_status[idx] == DATA_POOL_HEALTH_CORRUPT) ||
                (ctx->hw_fault_flags[idx] != 0U))
            {
                status = DATA_POOL_ERR_CORRUPT;
            }
            else
            {
                status = ReadRawFromRam(ctx, desc, out_buf);
            }

            DataPool_PlatformUnlock();
        }
    }

    return status;
}

DataPool_StatusType DataPool_Write(DataPool_CtxType *ctx, DataPool_IdType id,
                                   const void *in_buf, size_t buf_size)
{
    DataPool_StatusType          status = DATA_POOL_OK;
    const DataPool_ItemDescType *desc   = NULL;

    if (ctx == NULL)
    {
        status = DATA_POOL_ERR_INVALID_ARG;
    }
    else if (!ctx->initialized)
    {
        status = DATA_POOL_ERR_NOT_INIT;
    }
    else
    {
        desc   = GetItemDesc(ctx, id);
        status = ValidateWritePayload(desc, in_buf, buf_size);

        if (status == DATA_POOL_OK)
        {
            if (!DataPool_PlatformLock())
            {
                status = DATA_POOL_ERR_LOCK_FAILED;
            }
            else
            {
                size_t idx = (size_t)((uint32_t)id);

                status = WriteRawToRam(desc, in_buf);
                if (status == DATA_POOL_OK)
                {
                    ctx->health_status[idx]  = DATA_POOL_HEALTH_OK;
                    ctx->hw_fault_flags[idx] = 0U;
                    if (desc->persistent)
                    {
                        ctx->dirty_flags[idx] = true;
                    }
                }

                DataPool_PlatformUnlock();
            }
        }
    }

    return status;
}

DataPool_StatusType DataPool_Save(DataPool_CtxType *ctx, DataPool_IdType id)
{
    DataPool_StatusType          status = DATA_POOL_OK;
    const DataPool_ItemDescType *desc   = NULL;
    uint8_t                      raw_buf[DATA_POOL_MAX_ITEM_SIZE];
    uint8_t                      nvm_buf[DATA_POOL_MAX_ITEM_SIZE * 2U];

    if (ctx == NULL)
    {
        status = DATA_POOL_ERR_INVALID_ARG;
    }
    else if (!ctx->initialized)
    {
        status = DATA_POOL_ERR_NOT_INIT;
    }
    else
    {
        desc = GetItemDesc(ctx, id);
        if (desc == NULL)
        {
            status = DATA_POOL_ERR_INVALID_ARG;
        }
        else if (!desc->persistent)
        {
            status = DATA_POOL_ERR_NOT_PERSISTENT;
        }
        else if (!DataPool_PlatformLock())
        {
            status = DATA_POOL_ERR_LOCK_FAILED;
        }
        else
        {
            size_t idx = (size_t)((uint32_t)id);

            if ((ctx->health_status[idx] == DATA_POOL_HEALTH_CORRUPT) ||
                (ctx->hw_fault_flags[idx] != 0U))
            {
                status = DATA_POOL_ERR_CORRUPT;
            }
            else
            {
                status = ReadRawFromRam(ctx, desc, raw_buf);
            }

            DataPool_PlatformUnlock();

            if ((status == DATA_POOL_OK) || (status == DATA_POOL_OK_CORRECTED))
            {
                DataPool_StatusType read_status = status;
                const void         *write_ptr   = NULL;
                size_t              write_len   = 0U;

                if (DATA_POOL_NVM_HAS_HW_ECC == 0)
                {
                    status =
                        DataPool_EccEncode(raw_buf, desc->size_bytes, nvm_buf,
                                           sizeof(nvm_buf), &write_len);
                    write_ptr = nvm_buf;
                }
                else
                {
                    write_len = desc->size_bytes;
                    write_ptr = raw_buf;
                    status    = DATA_POOL_OK;
                }

                if (status == DATA_POOL_OK)
                {
                    DataPool_StatusType nvm_st = DataPool_PlatformNvmWrite(
                        desc->nvm_key, write_ptr, write_len);

                    if (DataPool_PlatformLock())
                    {
                        if (nvm_st == DATA_POOL_OK)
                        {
                            ctx->dirty_flags[idx]     = false;
                            ctx->needs_nvm_scrub[idx] = false;
                            status                    = read_status;
                        }
                        else
                        {
                            ctx->nvm_errors += 1U;
                            status = DATA_POOL_ERR_NVM_IO;
                        }
                        DataPool_PlatformUnlock();
                    }
                    else
                    {
                        status = DATA_POOL_ERR_LOCK_FAILED;
                    }
                }
            }
        }
    }

    return status;
}

DataPool_StatusType DataPool_SaveAllDirty(DataPool_CtxType *ctx)
{
    DataPool_StatusType status = DATA_POOL_OK;

    if (ctx == NULL)
    {
        status = DATA_POOL_ERR_INVALID_ARG;
    }
    else if (!ctx->initialized)
    {
        status = DATA_POOL_ERR_NOT_INIT;
    }
    else
    {
        size_t i;

        for (i = 0U; i < ctx->descriptor_count; i += 1U)
        {
            const DataPool_ItemDescType *desc = &ctx->descriptors[i];

            if (desc->persistent)
            {
                bool need_save = false;

                if (!DataPool_PlatformLock())
                {
                    status = DATA_POOL_ERR_LOCK_FAILED;
                    break;
                }
                need_save = ctx->dirty_flags[i] || ctx->needs_nvm_scrub[i];
                DataPool_PlatformUnlock();

                if (need_save)
                {
                    DataPool_StatusType item_st = DataPool_Save(ctx, desc->id);
                    if ((item_st != DATA_POOL_OK) &&
                        (item_st != DATA_POOL_OK_CORRECTED) &&
                        (status == DATA_POOL_OK))
                    {
                        status = item_st;
                    }
                }
            }
        }
    }

    return status;
}

DataPool_StatusType DataPool_ReloadFromNvm(DataPool_CtxType *ctx,
                                           DataPool_IdType   id)
{
    DataPool_StatusType          status = DATA_POOL_OK;
    const DataPool_ItemDescType *desc   = NULL;

    if (ctx == NULL)
    {
        status = DATA_POOL_ERR_INVALID_ARG;
    }
    else if (!ctx->initialized)
    {
        status = DATA_POOL_ERR_NOT_INIT;
    }
    else
    {
        desc = GetItemDesc(ctx, id);
        if (desc == NULL)
        {
            status = DATA_POOL_ERR_INVALID_ARG;
        }
        else if (!desc->persistent)
        {
            status = DATA_POOL_ERR_NOT_PERSISTENT;
        }
        else if (!DataPool_PlatformLock())
        {
            status = DATA_POOL_ERR_LOCK_FAILED;
        }
        else
        {
            status = LoadFromNvmIntoRam(ctx, desc);
            DataPool_PlatformUnlock();
        }
    }

    return status;
}

DataPool_StatusType DataPool_ResetToDefault(DataPool_CtxType *ctx,
                                            DataPool_IdType   id)
{
    DataPool_StatusType          status = DATA_POOL_OK;
    const DataPool_ItemDescType *desc   = NULL;

    if (ctx == NULL)
    {
        status = DATA_POOL_ERR_INVALID_ARG;
    }
    else if (!ctx->initialized)
    {
        status = DATA_POOL_ERR_NOT_INIT;
    }
    else
    {
        desc = GetItemDesc(ctx, id);
        if (desc == NULL)
        {
            status = DATA_POOL_ERR_INVALID_ARG;
        }
        else if (!DataPool_PlatformLock())
        {
            status = DATA_POOL_ERR_LOCK_FAILED;
        }
        else
        {
            size_t idx = (size_t)((uint32_t)id);

            status = WriteRawToRam(desc, desc->default_ptr);
            if (status == DATA_POOL_OK)
            {
                ctx->health_status[idx]   = DATA_POOL_HEALTH_DEFAULT;
                ctx->hw_fault_flags[idx]  = 0U;
                ctx->needs_nvm_scrub[idx] = false;
                ctx->dirty_flags[idx]     = desc->persistent;
            }

            DataPool_PlatformUnlock();
        }
    }

    return status;
}

DataPool_StatusType DataPool_GetHealth(const DataPool_CtxType *ctx,
                                       DataPool_IdType         id,
                                       DataPool_HealthType    *out_health)
{
    DataPool_StatusType          status = DATA_POOL_OK;
    const DataPool_ItemDescType *desc   = NULL;

    if (ctx == NULL)
    {
        status = DATA_POOL_ERR_INVALID_ARG;
    }
    else if (!ctx->initialized)
    {
        status = DATA_POOL_ERR_NOT_INIT;
    }
    else
    {
        desc = GetItemDesc(ctx, id);
        if ((desc == NULL) || (out_health == NULL))
        {
            status = DATA_POOL_ERR_INVALID_ARG;
        }
        else if (!DataPool_PlatformLock())
        {
            status = DATA_POOL_ERR_LOCK_FAILED;
        }
        else
        {
            size_t idx = (size_t)((uint32_t)id);

            if (ctx->hw_fault_flags[idx] != 0U)
            {
                *out_health = DATA_POOL_HEALTH_CORRUPT;
            }
            else
            {
                *out_health = ctx->health_status[idx];
            }

            DataPool_PlatformUnlock();
        }
    }

    return status;
}

DataPool_StatusType DataPool_GetStats(const DataPool_CtxType *ctx,
                                      DataPool_StatsType     *out_stats)
{
    DataPool_StatusType status = DATA_POOL_OK;

    if ((ctx == NULL) || (out_stats == NULL))
    {
        status = DATA_POOL_ERR_INVALID_ARG;
    }
    else if (!ctx->initialized)
    {
        status = DATA_POOL_ERR_NOT_INIT;
    }
    else if (!DataPool_PlatformLock())
    {
        status = DATA_POOL_ERR_LOCK_FAILED;
    }
    else
    {
        out_stats->sw_ecc_corrected     = ctx->sw_ecc_corrected;
        out_stats->sw_ecc_uncorrectable = ctx->sw_ecc_uncorrectable;
        out_stats->hw_ecc_single_bit    = ctx->hw_ecc_single_bit;
        out_stats->hw_ecc_double_bit    = ctx->hw_ecc_double_bit;
        out_stats->nvm_errors           = ctx->nvm_errors;
        DataPool_PlatformUnlock();
    }

    return status;
}

DataPool_StatusType DataPool_ReportHwEccError(
    DataPool_CtxType *ctx, const DataPool_HwEccEventType *event)
{
    DataPool_StatusType status = DATA_POOL_OK;

    if ((ctx == NULL) || (event == NULL))
    {
        status = DATA_POOL_ERR_INVALID_ARG;
    }
    else if ((!ctx->initialized) || (ctx->descriptors == NULL))
    {
        status = DATA_POOL_ERR_NOT_INIT;
    }
    else if (event->has_addr)
    {
        bool matched = false;

        /*
         * RAM events are matched against each item's RAM buffer range.
         * NVM events are matched against the persistent item's NVM slot,
         * addressed by its nvm_key: [nvm_key, nvm_key + size_bytes).
         */
        if ((event->source == DATA_POOL_MEM_RAM) ||
            (event->source == DATA_POOL_MEM_NVM))
        {
            size_t i;

            for (i = 0U; i < ctx->descriptor_count; i += 1U)
            {
                const DataPool_ItemDescType *d     = &ctx->descriptors[i];
                uintptr_t                    start = 0U;
                uintptr_t                    end   = 0U;

                if (event->source == DATA_POOL_MEM_RAM)
                {
                    start = (uintptr_t)d->ram_ptr;
                    end   = start + (uintptr_t)d->ram_size_bytes;
                }
                else if (d->persistent)
                {
                    start = (uintptr_t)d->nvm_key;
                    end   = start + (uintptr_t)d->size_bytes;
                }
                else
                {
                    continue;
                }

                if ((event->fault_addr >= start) && (event->fault_addr < end))
                {
                    matched = true;
                    if (event->severity == DATA_POOL_ECC_DOUBLE_BIT)
                    {
                        ctx->hw_ecc_double_bit += 1U;
                        ctx->hw_fault_flags[i] = 1U;
                        EmitFault(d->id, event->source, event->severity,
                                  DATA_POOL_ERR_CORRUPT);
                    }
                    else
                    {
                        ctx->hw_ecc_single_bit += 1U;
                        EmitFault(d->id, event->source, event->severity,
                                  DATA_POOL_OK_CORRECTED);
                    }
                    break;
                }
            }
        }

        if (!matched)
        {
            status = DATA_POOL_ERR_NOT_IN_POOL;
        }
    }
    else
    {
        if (event->severity == DATA_POOL_ECC_DOUBLE_BIT)
        {
            size_t i;

            ctx->hw_ecc_double_bit += 1U;
            for (i = 0U; i < ctx->descriptor_count; i += 1U)
            {
                const DataPool_ItemDescType *d = &ctx->descriptors[i];

                if (((event->source == DATA_POOL_MEM_RAM) &&
                     (d->protection_class == DATA_POOL_PROT_HW_ECC)) ||
                    ((event->source == DATA_POOL_MEM_NVM) && (d->persistent)))
                {
                    ctx->hw_fault_flags[i] = 1U;
                }
            }
            EmitFault(DATA_POOL_ID_MAX, event->source, event->severity,
                      DATA_POOL_ERR_CORRUPT);
        }
        else
        {
            ctx->hw_ecc_single_bit += 1U;
            EmitFault(DATA_POOL_ID_MAX, event->source, event->severity,
                      DATA_POOL_OK_CORRECTED);
        }
    }

    return status;
}
