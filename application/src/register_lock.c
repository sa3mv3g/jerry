/*
 * Copyright (c) 2026
 * All rights reserved.
 */

#include "register_lock.h"

#include <stdbool.h>
#include <stdint.h>

#include "app_log.h"
#include "tx_api.h"

/** Static ThreadX mutex guarding the shared Modbus register data. */
static TX_MUTEX s_register_mutex;

/** True once RegisterLock_Init() has created the mutex. */
static bool s_register_mutex_ready = false;

void RegisterLock_Init(void)
{
    char name[] = "register_lock";
    /* Static allocation; safe to call before threads start. */
    s_register_mutex_ready =
        (tx_mutex_create(&s_register_mutex, name, TX_INHERIT) == TX_SUCCESS);
    if (!s_register_mutex_ready)
    {
        /* Surface the failure: register access will be unprotected. */
        LOG_ERR(
            "[RegisterLock] mutex creation failed; register access is "
            "NOT protected");
    }
}

void RegisterLock_Acquire(void)
{
    if (s_register_mutex_ready)
    {
        (void)tx_mutex_get(&s_register_mutex, TX_WAIT_FOREVER);
    }
    else
    {
        /* Mutex unavailable: flag the unprotected access every time. */
        LOG_WRN("[RegisterLock] acquire without mutex (unprotected)");
    }
}

void RegisterLock_Release(void)
{
    if (s_register_mutex_ready)
    {
        (void)tx_mutex_put(&s_register_mutex);
    }
}
