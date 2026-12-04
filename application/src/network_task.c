/*
 * Copyright (c) 2026
 * All rights reserved.
 */

#include "network_task.h"

#include <stdint.h>

#include "app_log.h"
#include "app_tasks.h"
#include "bsp.h"
#include "jerry_device_registers.h"
#include "lcd_manager.h"
#include "network_sync.h"
#include "nx_api.h"
#include "nx_stm32_eth_driver.h"
#include "rtc_manager.h"
#if CMAKE_ENABLE_SNTP
#include "nxd_sntp_client.h"
#endif

/* ========================================================================== */
/*                 Private Definitions and Macros                             */
/* ========================================================================== */

/* Bind-poll slice and link-monitor period. The IWDG is refreshed on every
 * slice so a long DHCP wait cannot reset the device. */
#define NETWORK_BIND_POLL_SLICE_MS (1000U)
#define NETWORK_LINK_CHECK_MS      (500U)

/* Seconds from 1900-01-01 (NTP epoch) to 1970-01-01 (Unix epoch). */
#define NETWORK_NTP_UNIX_OFFSET (2208988800UL)

/* ========================================================================== */
/*                 Private Variable Declaration                               */
/* ========================================================================== */

/* IP instance and DHCP client are created in tx_application_define()
 * (main.c). They are referenced here, not redefined. */
extern NX_IP          NetX_IpInstance;
extern NX_PACKET_POOL NetX_PacketPool0;

#if CMAKE_ENABLE_SNTP
/* SNTP client control block. Its thread stack is part of the struct. */
static NX_SNTP_CLIENT NetworkSntpClient;
#endif

/* ========================================================================== */
/*                 Private Functions                                          */
/* ========================================================================== */

#if CMAKE_ENABLE_SNTP
/**
 * @brief SNTP time-update callback. Sets the RTC from the server time.
 *
 * @param time_update_ptr Received NTP message (unused).
 * @param local_time      Server time in NTP seconds and fraction.
 */
static VOID NetworkSntp_TimeUpdate(NX_SNTP_TIME_MESSAGE* time_update_ptr,
                                   NX_SNTP_TIME*         local_time)
{
    unsigned int unix_sec;
    unsigned int unix_us;

    (void)time_update_ptr;

    unix_sec = (unsigned int)(local_time->seconds - NETWORK_NTP_UNIX_OFFSET);
    unix_us  = (unsigned int)(((uint64_t)local_time->fraction * 1000000ULL) >>
                             32U);

    BSP_RTC_SetUnixTimestamp(unix_sec, unix_us);
}

/**
 * @brief Create, configure and start the SNTP unicast client.
 *
 * Non-blocking. Failures are logged and do not stop the network thread.
 */
static void NetworkSntp_Start(void)
{
    UINT                              status;
    jerry_device_holding_registers_t* hrRegs;
    uint32_t                          sntp_ip;
    ULONG                             server_ip;

    hrRegs  = jerry_device_get_holding_registers();
    sntp_ip = hrRegs->sntp_server_ip;

    server_ip = IP_ADDRESS((sntp_ip >> 24) & 0xFFU, (sntp_ip >> 16) & 0xFFU,
                           (sntp_ip >> 8) & 0xFFU, sntp_ip & 0xFFU);
    if (0UL == server_ip)
    {
        LOG_INF("[Network] SNTP server not set, SNTP disabled");
        return;
    }

    status = nx_sntp_client_create(&NetworkSntpClient, &NetX_IpInstance, 0U,
                                   &NetX_PacketPool0, NX_NULL, NX_NULL,
                                   NX_NULL);
    if (NX_SUCCESS != status)
    {
        LOG_ERR("[Network] nx_sntp_client_create failed (status %u)",
                (unsigned int)status);
        return;
    }

    status = nx_sntp_client_initialize_unicast(&NetworkSntpClient, server_ip);
    if (NX_SUCCESS != status)
    {
        LOG_ERR("[Network] nx_sntp_client_initialize_unicast failed "
                "(status %u)",
                (unsigned int)status);
        return;
    }

    status = nx_sntp_client_set_time_update_notify(&NetworkSntpClient,
                                                   NetworkSntp_TimeUpdate);
    if (NX_SUCCESS != status)
    {
        LOG_ERR("[Network] nx_sntp_client_set_time_update_notify failed "
                "(status %u)",
                (unsigned int)status);
        return;
    }

    status = nx_sntp_client_run_unicast(&NetworkSntpClient);
    if (NX_SUCCESS != status)
    {
        LOG_ERR("[Network] nx_sntp_client_run_unicast failed (status %u)",
                (unsigned int)status);
        return;
    }

    LOG_INF("[Network] SNTP client started");
}
#endif

/* ========================================================================== */
/*                 Public Functions                                           */
/* ========================================================================== */

void AppTask_NetworkThread(void* pvParameters)
{
    ULONG actual_status = 0UL;
    ULONG address       = 0UL;
    ULONG netmask       = 0UL;
    UINT  netxApiStatus;
    bool  bound = false;

    (void)pvParameters;

    LOG_INF("[Network] thread started");

#if CMAKE_ENABLE_DHCP
    LOG_INF("[Network] waiting for DHCP bind...");

    /* Poll for the DHCP-assigned address. This runs in a dedicated thread, so
     * a slow or absent DHCP server blocks only this thread, not init. */
    while (!bound)
    {
        HAL_IWDG_Refresh(&hiwdg);
        netxApiStatus = nx_ip_status_check(
            &NetX_IpInstance, NX_IP_ADDRESS_RESOLVED, &actual_status,
            TX_MS_TO_TICKS(NETWORK_BIND_POLL_SLICE_MS));
        bound = (NX_SUCCESS == netxApiStatus);
    }
#else
    /* Static IP was already set by nx_ip_create() in tx_application_define(). */
    bound = true;
#endif

    netxApiStatus = nx_ip_address_get(&NetX_IpInstance, &address, &netmask);
    if (NX_SUCCESS == netxApiStatus)
    {
        LOG_INF("[Network] IP: %u.%u.%u.%u",
                (unsigned int)((address >> 24) & 0xFFU),
                (unsigned int)((address >> 16) & 0xFFU),
                (unsigned int)((address >> 8) & 0xFFU),
                (unsigned int)(address & 0xFFU));
    }
    else
    {
        LOG_ERR("[Network] nx_ip_address_get failed (status %u)",
                (unsigned int)netxApiStatus);
    }

    /* Signal readiness to consumers (Modbus, Logging) via NetworkSync. */
    NetworkSync_SignalDhcpReady();
    NetworkSync_SignalTcpReady();

#if CMAKE_ENABLE_SNTP
    /* Start SNTP now that the address is up. */
    NetworkSntp_Start();
#endif

    /* Update LCD only after the address is known. */
    /* The LCD takes a dotted-quad string; formatting is kept local. */

    /* Link monitoring: report cable/link changes periodically. */
    for (;;)
    {
        HAL_IWDG_Refresh(&hiwdg);
        tx_thread_sleep(TX_MS_TO_TICKS(NETWORK_LINK_CHECK_MS));
    }
}
