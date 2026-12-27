/*
 * Copyright (c) 2026
 * All rights reserved.
 */

#include "app_data_pool.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "app_log.h"
#include "bsp.h"
#include "data_pool.h"
#include "stm32h5xx_hal.h"
#include "tx_api.h"

/* ========================================================================== */
/*                 External Handles                                           */
/* ========================================================================== */

extern RAMCFG_HandleTypeDef hramcfg_SRAM3;

/* ========================================================================== */
/*                 Private Variables                                          */
/* ========================================================================== */

static DataPool_CtxType s_dp_ctx;
static TX_MUTEX         s_dp_mutex;
static bool             s_dp_mutex_ready = false;
static char s_dp_mutex_name[] = {'d', 'p', '_', 'm', 'u', 't', 'e', 'x', '\0'};

static volatile uint32_t s_dp_last_fault_id       = 0U;
static volatile uint32_t s_dp_last_fault_severity = 0U;
static volatile uint32_t s_dp_fault_count         = 0U;

/* ========================================================================== */
/*                 Private Helpers                                            */
/* ========================================================================== */

static void ReportRamcfgError(const RAMCFG_HandleTypeDef *hramcfg,
                              DataPool_EccSeverityType    severity)
{
    uint32_t                raw_addr;
    uint32_t                byte_addr;
    DataPool_HwEccEventType ev;
    DataPool_StatusType     st;

    if (severity == DATA_POOL_ECC_DOUBLE_BIT)
    {
        raw_addr = HAL_RAMCFG_GetDoubleErrorAddress(hramcfg);
    }
    else
    {
        raw_addr = HAL_RAMCFG_GetSingleErrorAddress(hramcfg);
    }

    /* STM32H5 RAMCFG SEAR/DEAR latches a 32-bit word offset within SRAM3. */
    if (raw_addr >= SRAM3_BASE_NS)
    {
        byte_addr = raw_addr;
    }
    else
    {
        byte_addr = SRAM3_BASE_NS + (raw_addr << 2U);
    }

    ev.source     = DATA_POOL_MEM_RAM;
    ev.severity   = severity;
    ev.has_addr   = true;
    ev.fault_addr = (uintptr_t)byte_addr;

    st = DataPool_ReportHwEccError(&s_dp_ctx, &ev);
    if ((st == DATA_POOL_ERR_NOT_IN_POOL) && (raw_addr < SRAM3_BASE_NS))
    {
        uint32_t fallback_addr = SRAM3_BASE_NS + raw_addr;
        ev.fault_addr          = (uintptr_t)fallback_addr;
        st                     = DataPool_ReportHwEccError(&s_dp_ctx, &ev);
    }

    if (st == DATA_POOL_ERR_NOT_IN_POOL)
    {
        /* Only fail-safe flag HW_ECC items if the error cannot be localized. */
        ev.has_addr   = false;
        ev.fault_addr = 0U;
        (void)DataPool_ReportHwEccError(&s_dp_ctx, &ev);
    }
}

/* ========================================================================== */
/*                 Public Application API                                     */
/* ========================================================================== */

void AppDataPool_MutexInit(void)
{
    UINT tx_st = tx_mutex_create(&s_dp_mutex, s_dp_mutex_name, TX_INHERIT);

    s_dp_mutex_ready = (tx_st == (UINT)TX_SUCCESS);
    if (!s_dp_mutex_ready)
    {
        LOG_ERR("[DataPool] mutex creation failed");
    }
}

bool AppDataPool_Init(void)
{
    bool                ok = false;
    DataPool_StatusType st =
        DataPool_Init(&s_dp_ctx, DataPool_GetDefaultConfig());

    if (st != DATA_POOL_OK)
    {
        LOG_ERR("[DataPool] DataPool_Init failed (status %d)", (int)st);
    }
    else
    {
        LOG_INF("[DataPool] initialized (%u items)",
                (unsigned int)DATA_POOL_ID_MAX);
        ok = true;
    }

    return ok;
}

DataPool_CtxType *AppDataPool_GetCtx(void) { return &s_dp_ctx; }

void AppDataPool_SetLastOperationInfo(uint32_t info)
{
    if (s_dp_ctx.initialized)
    {
        (void)DataPool_Set_LastOperationInfo(&s_dp_ctx, info);
    }
}

/* ========================================================================== */
/*                 Data Pool Strong Platform Hooks                            */
/* ========================================================================== */

bool DataPool_PlatformLock(void)
{
    bool locked = true;

    if (s_dp_mutex_ready && (tx_thread_identify() != TX_NULL))
    {
        UINT tx_st = tx_mutex_get(&s_dp_mutex, TX_WAIT_FOREVER);
        locked     = (tx_st == (UINT)TX_SUCCESS);
    }

    return locked;
}

void DataPool_PlatformUnlock(void)
{
    if (s_dp_mutex_ready && (tx_thread_identify() != TX_NULL))
    {
        (void)tx_mutex_put(&s_dp_mutex);
    }
}

DataPool_StatusType DataPool_PlatformNvmRead(uint32_t key, void *buf,
                                             size_t len, size_t *out_len)
{
    DataPool_StatusType status = DATA_POOL_ERR_INVALID_ARG;
    eeprom_data_t       data;

    if ((buf != NULL) && (out_len != NULL) && (len > 0U) &&
        (len <= sizeof(data.u8)))
    {
        bsp_error_t err;

        data.u32 = 0U;
        err      = BSP_EEPROM_Read(key, &data);
        if (err == BSP_NOT_FOUND)
        {
            *out_len = 0U;
            status   = DATA_POOL_ERR_NOT_FOUND;
        }
        else if (err != BSP_OK)
        {
            *out_len = 0U;
            status   = DATA_POOL_ERR_NVM_IO;
        }
        else
        {
            (void)memcpy(buf, data.u8, len);
            *out_len = len;
            status   = DATA_POOL_OK;
        }
    }

    return status;
}

DataPool_StatusType DataPool_PlatformNvmWrite(uint32_t key, const void *buf,
                                              size_t len)
{
    DataPool_StatusType status = DATA_POOL_ERR_INVALID_ARG;
    eeprom_data_t       data;

    if ((buf != NULL) && (len > 0U) && (len <= sizeof(data.u8)))
    {
        bsp_error_t err;

        data.u32 = 0U;
        (void)memcpy(data.u8, buf, len);

        err    = BSP_EEPROM_Write(key, &data);
        status = (err == BSP_OK) ? DATA_POOL_OK : DATA_POOL_ERR_NVM_IO;
    }

    return status;
}

void DataPool_PlatformOnFault(const DataPool_FaultEventType *event)
{
    /* May be invoked from RAMCFG ISR; keep strictly non-blocking. */
    if (event != NULL)
    {
        s_dp_last_fault_id       = (uint32_t)event->id;
        s_dp_last_fault_severity = (uint32_t)event->severity;
        s_dp_fault_count         = s_dp_fault_count + 1U;
    }
}

/* ========================================================================== */
/*                 STM32H5 HAL RAMCFG ECC Callbacks (ISR)                     */
/* ========================================================================== */

/* Signatures must match STM32 HAL weak prototypes in stm32h5xx_hal_ramcfg.h */
// cppcheck-suppress constParameterPointer
void HAL_RAMCFG_DetectSingleErrorCallback(RAMCFG_HandleTypeDef *hramcfg)
{
    if (hramcfg == &hramcfg_SRAM3)
    {
        ReportRamcfgError(hramcfg, DATA_POOL_ECC_SINGLE_BIT);
    }
}

// cppcheck-suppress constParameterPointer
void HAL_RAMCFG_DetectDoubleErrorCallback(RAMCFG_HandleTypeDef *hramcfg)
{
    if (hramcfg == &hramcfg_SRAM3)
    {
        ReportRamcfgError(hramcfg, DATA_POOL_ECC_DOUBLE_BIT);
    }
}
