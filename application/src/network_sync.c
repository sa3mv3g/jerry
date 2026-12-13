/*
 * Copyright (c) 2026
 * All rights reserved.
 */

#include "network_sync.h"

#include <stdint.h>

#include "app_tasks.h"

/* ========================================================================== */
/*                 Private Definitions and Macros                             */
/* ========================================================================== */

#define NETWORK_SYNC_TIMEOUT_MS (1000U)

/* One bit per readiness condition. */
#define NETWORK_SYNC_TCP_READY_BIT  (0x1UL)
#define NETWORK_SYNC_DHCP_READY_BIT (0x2UL)

/* ========================================================================== */
/*                 Private Variable Declaration                               */
/* ========================================================================== */

/* ThreadX event-flags group. Statically allocated; created in NetworkSync_Init
 * which runs in main() before tx_kernel_enter(). */
static TX_EVENT_FLAGS_GROUP NetworkSync_Events;

/* ========================================================================== */
/*                 Public Functions                                           */
/* ========================================================================== */

void NetworkSync_Init(void)
{
    char name[] = "Network Sync Events";
    (void)tx_event_flags_create(&NetworkSync_Events, name);
}

void NetworkSync_SignalTcpReady(void)
{
    (void)tx_event_flags_set(&NetworkSync_Events, NETWORK_SYNC_TCP_READY_BIT,
                             TX_OR);
}

bool NetworkSync_WaitForTcpReady(void)
{
    ULONG actual_flags = 0UL;
    UINT  status;

    /* Non-clearing wait: other consumers must also observe the bit. */
    status = tx_event_flags_get(&NetworkSync_Events, NETWORK_SYNC_TCP_READY_BIT,
                                TX_AND, &actual_flags,
                                TX_MS_TO_TICKS(NETWORK_SYNC_TIMEOUT_MS));

    /* true: TCP stack is ready; false: timeout. */
    return (TX_SUCCESS == status) &&
           ((actual_flags & NETWORK_SYNC_TCP_READY_BIT) != 0UL);
}

void NetworkSync_SignalDhcpReady(void)
{
    (void)tx_event_flags_set(&NetworkSync_Events, NETWORK_SYNC_DHCP_READY_BIT,
                             TX_OR);
}

bool NetworkSync_WaitForDhcpReady(void)
{
    ULONG actual_flags = 0UL;
    UINT  status;

    /* Non-clearing wait: other consumers must also observe the bit. */
    status = tx_event_flags_get(
        &NetworkSync_Events, NETWORK_SYNC_DHCP_READY_BIT, TX_AND, &actual_flags,
        TX_MS_TO_TICKS(NETWORK_SYNC_TIMEOUT_MS));

    /* true: DHCP has bound an address; false: timeout. */
    return (TX_SUCCESS == status) &&
           ((actual_flags & NETWORK_SYNC_DHCP_READY_BIT) != 0UL);
}
