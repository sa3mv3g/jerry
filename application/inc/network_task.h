/*
 * Copyright (c) 2026
 * All rights reserved.
 */

#ifndef NETWORK_TASK_H
#define NETWORK_TASK_H

#include "tx_api.h"

/*
 * NetX Duo network bring-up thread. Waits for the DHCP bind (or uses the
 * static IP), signals the network-ready events consumed by Modbus and
 * Logging, and then runs link monitoring.
 */

void AppTask_NetworkThread(ULONG pvParameters);

#endif /* NETWORK_TASK_H */
