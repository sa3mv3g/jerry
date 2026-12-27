/*
 * Copyright (c) 2026
 * All rights reserved.
 */

#ifndef APP_DATA_POOL_H
#define APP_DATA_POOL_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

    struct DataPool_Ctx;

    /**
     * @brief Create the ThreadX mutex backing DataPool_PlatformLock/Unlock.
     *
     * Call once during tx_application_define() before threads start.
     */
    void AppDataPool_MutexInit(void);

    /**
     * @brief Initialize the Central Data Pool and load persistent items from
     * NVM.
     *
     * Call once during tx_application_define() after
     * BSP_I2C_Controller_MutexInit() and AppDataPool_MutexInit(), before
     * application threads are created.
     *
     * @return true if initialization succeeded, false otherwise.
     */
    bool AppDataPool_Init(void);

    /**
     * @brief Get pointer to the global application Data Pool context.
     *
     * @return Pointer to the static DataPool_CtxType instance.
     */
    struct DataPool_Ctx *AppDataPool_GetCtx(void);

    /**
     * @brief Record the latest EEPROM / NVM operation status in the Data Pool.
     *
     * Safe to invoke from BSP_EEPROM_Write() because DataPool_Save() releases
     * the pool mutex before calling DataPool_PlatformNvmWrite().
     *
     * @param[in] info Status value to store in LastOperationInfo.
     */
    void AppDataPool_SetLastOperationInfo(uint32_t info);

#ifdef __cplusplus
}
#endif

#endif /* APP_DATA_POOL_H */
