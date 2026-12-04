/*
 * Copyright (c) 2026
 * All rights reserved.
 */

#ifndef APP_NETWORK_SYNC_H
#define APP_NETWORK_SYNC_H

#include <stdbool.h>

#include "tx_api.h"

void NetworkSync_Init(void);

void NetworkSync_SignalTcpReady(void);
bool NetworkSync_WaitForTcpReady(void);

void NetworkSync_SignalDhcpReady(void);
bool NetworkSync_WaitForDhcpReady(void);

#endif /* APP_NETWORK_SYNC_H */
