/*
 * Copyright (c) 2026
 * All rights reserved.
 */

#ifndef APP_NETWORK_SYNC_H
#define APP_NETWORK_SYNC_H

#include "tx_api.h"

/* Return values for the WaitFor* functions. Kept as the same names/values
 * that the callers (modbus_task.c, logging_task.c) already compare against. */
#ifndef pdTRUE
#define pdTRUE (1)
#endif
#ifndef pdFALSE
#define pdFALSE (0)
#endif

void NetworkSync_Init(void);

void NetworkSync_SignalTcpReady(void);
UINT NetworkSync_WaitForTcpReady(void);

void NetworkSync_SignalDhcpReady(void);
UINT NetworkSync_WaitForDhcpReady(void);

#endif /* APP_NETWORK_SYNC_H */
