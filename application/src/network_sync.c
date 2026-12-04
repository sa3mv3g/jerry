/*
 * Copyright (c) 2026
 * All rights reserved.
 */

#include "network_sync.h"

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
static TX_EVENT_FLAGS_GROUP xNetworkEvents;

/* ========================================================================== */
/*                 Public Functions                                           */
/* ========================================================================== */

void NetworkSync_Init(void)
{
    (void)tx_event_flags_create(&xNetworkEvents, "Network Sync Events");
}

void NetworkSync_SignalTcpReady(void)
{
    (void)tx_event_flags_set(&xNetworkEvents, NETWORK_SYNC_TCP_READY_BIT,
                             TX_OR);
}

UINT NetworkSync_WaitForTcpReady(void)
{
    ULONG actual_flags = 0UL;
    UINT  status;

    /* Non-clearing wait: other consumers must also observe the bit. */
    status = tx_event_flags_get(&xNetworkEvents, NETWORK_SYNC_TCP_READY_BIT,
                                TX_AND, &actual_flags,
                                TX_MS_TO_TICKS(NETWORK_SYNC_TIMEOUT_MS));

    if ((TX_SUCCESS == status) &&
        ((actual_flags & NETWORK_SYNC_TCP_READY_BIT) != 0UL))
    {
        return pdTRUE; /* TCP stack is ready */
    }

    return pdFALSE; /* Timeout: TCP stack did not become ready */
}

void NetworkSync_SignalDhcpReady(void)
{
    (void)tx_event_flags_set(&xNetworkEvents, NETWORK_SYNC_DHCP_READY_BIT,
                             TX_OR);
}

UINT NetworkSync_WaitForDhcpReady(void)
{
    ULONG actual_flags = 0UL;
    UINT  status;

    /* Non-clearing wait: other consumers must also observe the bit. */
    status = tx_event_flags_get(&xNetworkEvents, NETWORK_SYNC_DHCP_READY_BIT,
                                TX_AND, &actual_flags,
                                TX_MS_TO_TICKS(NETWORK_SYNC_TIMEOUT_MS));

    if ((TX_SUCCESS == status) &&
        ((actual_flags & NETWORK_SYNC_DHCP_READY_BIT) != 0UL))
    {
        return pdTRUE; /* DHCP has bound an address */
    }

    return pdFALSE; /* Timeout: DHCP did not bind in time */
}
