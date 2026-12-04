/*
 * Copyright (c) 2026
 * All rights reserved.
 */

#include "register_lock.h"

#include <stdbool.h>

#include "tx_api.h"

/** Static ThreadX mutex guarding the shared Modbus register data. */
static TX_MUTEX s_register_mutex;

/** True once RegisterLock_Init() has created the mutex. */
static bool s_register_mutex_ready = false;

void RegisterLock_Init(void)
{
    /* Static allocation; safe to call before threads start. */
    s_register_mutex_ready =
        (tx_mutex_create(&s_register_mutex, "register_lock", TX_INHERIT) ==
         TX_SUCCESS);
}

void RegisterLock_Acquire(void)
{
    if (s_register_mutex_ready)
    {
        (void)tx_mutex_get(&s_register_mutex, TX_WAIT_FOREVER);
    }
}

void RegisterLock_Release(void)
{
    if (s_register_mutex_ready)
    {
        (void)tx_mutex_put(&s_register_mutex);
    }
}
