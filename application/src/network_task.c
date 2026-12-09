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
#if CMAKE_ENABLE_DHCP
#include "nxd_dhcp_client.h"
#endif
#include "rtc_manager.h"
#if CMAKE_ENABLE_SNTP
#include "nxd_sntp_client.h"
#endif
#if CMAKE_ENABLE_MDNS
#include <stdio.h>

#include "nxd_mdns.h"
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

#if CMAKE_ENABLE_MDNS
/* mDNS responder sizing and service parameters (match the old lwIP setup). */
#define NETWORK_MDNS_STACK_SIZE       (2048U)
#define NETWORK_MDNS_LOCAL_CACHE_SIZE (1024U)
#define NETWORK_MDNS_PEER_CACHE_SIZE  (1024U)
#define NETWORK_MDNS_PRIORITY         (10U)
#define NETWORK_MDNS_SERVICE_TYPE     "_modbus._tcp"
#define NETWORK_MDNS_TTL              (120U)
#define NETWORK_MDNS_PORT             (502U)
#endif

/* ========================================================================== */
/*                 Private Variable Declaration                               */
/* ========================================================================== */

/* IP instance and DHCP client are created in tx_application_define()
 * (main.c). They are referenced here, not redefined. */
extern NX_IP          NetX_IpInstance;
extern NX_PACKET_POOL NetX_PacketPool0;
#if CMAKE_ENABLE_DHCP
extern NX_DHCP NetX_DhcpClient;
#endif

#if CMAKE_ENABLE_SNTP
/* SNTP client control block. Its thread stack is part of the struct. */
static NX_SNTP_CLIENT NetworkSntpClient;
#endif

#if CMAKE_ENABLE_MDNS
/* mDNS responder control block, stack and caches. Static, no heap. */
static NX_MDNS NetworkMdns;
static ULONG   NetworkMdnsStack[NETWORK_MDNS_STACK_SIZE / sizeof(ULONG)];
static ULONG
    NetworkMdnsLocalCache[NETWORK_MDNS_LOCAL_CACHE_SIZE / sizeof(ULONG)];
static ULONG NetworkMdnsPeerCache[NETWORK_MDNS_PEER_CACHE_SIZE / sizeof(ULONG)];
static char  NetworkMdnsHostname[32];
static bool  NetworkMdnsCreated = false;
static bool  NetworkMdnsRunning = false;
static bool  NetworkMdnsLinkUp  = false;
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
    unix_us =
        (unsigned int)(((uint64_t)local_time->fraction * 1000000ULL) >> 32U);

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

    status =
        nx_sntp_client_create(&NetworkSntpClient, &NetX_IpInstance, 0U,
                              &NetX_PacketPool0, NX_NULL, NX_NULL, NX_NULL);
    if (NX_SUCCESS != status)
    {
        LOG_ERR("[Network] nx_sntp_client_create failed (status %u)",
                (unsigned int)status);
        return;
    }

    status = nx_sntp_client_initialize_unicast(&NetworkSntpClient, server_ip);
    if (NX_SUCCESS != status)
    {
        LOG_ERR(
            "[Network] nx_sntp_client_initialize_unicast failed "
            "(status %u)",
            (unsigned int)status);
        (void)nx_sntp_client_delete(&NetworkSntpClient);
        return;
    }

    status = nx_sntp_client_set_time_update_notify(&NetworkSntpClient,
                                                   NetworkSntp_TimeUpdate);
    if (NX_SUCCESS != status)
    {
        LOG_ERR(
            "[Network] nx_sntp_client_set_time_update_notify failed "
            "(status %u)",
            (unsigned int)status);
        (void)nx_sntp_client_delete(&NetworkSntpClient);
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

#if CMAKE_ENABLE_MDNS
/**
 * @brief Register the _modbus._tcp service on the local link.
 *
 * @return NX_MDNS_SUCCESS on success, otherwise the NetX mDNS error.
 */
static UINT NetworkMdns_Register(void)
{
    UINT status;

    status = nx_mdns_enable(&NetworkMdns, 0U);
    if (NX_MDNS_SUCCESS != status)
    {
        LOG_ERR("[Network] nx_mdns_enable failed (status %u)",
                (unsigned int)status);
        return status;
    }

    status = nx_mdns_service_add(&NetworkMdns, (UCHAR*)NetworkMdnsHostname,
                                 (UCHAR*)NETWORK_MDNS_SERVICE_TYPE, NX_NULL,
                                 NX_NULL, NETWORK_MDNS_TTL, 0U, 0U,
                                 NETWORK_MDNS_PORT, NX_TRUE, 0U);
    if (NX_MDNS_SUCCESS != status)
    {
        LOG_ERR("[Network] nx_mdns_service_add failed (status %u)",
                (unsigned int)status);
        (void)nx_mdns_disable(&NetworkMdns, 0U);
        return status;
    }

    NetworkMdnsRunning = true;
    LOG_INF("[Network] mDNS service registered: %s", NetworkMdnsHostname);
    return NX_MDNS_SUCCESS;
}

/**
 * @brief Create the mDNS responder once and register the service.
 *
 * Non-blocking. Called after the IP address is valid.
 */
static void NetworkMdns_Start(void)
{
    UINT status;
    int  written;

    written = snprintf(NetworkMdnsHostname, sizeof(NetworkMdnsHostname),
                       "jerry-dev-%u", (unsigned int)BSP_GetDeviceAddress());
    if ((written < 0) || ((size_t)written >= sizeof(NetworkMdnsHostname)))
    {
        LOG_ERR("[Network] mDNS hostname build failed");
        return;
    }

    status = nx_mdns_create(&NetworkMdns, &NetX_IpInstance, &NetX_PacketPool0,
                            NETWORK_MDNS_PRIORITY, NetworkMdnsStack,
                            sizeof(NetworkMdnsStack),
                            (UCHAR*)NetworkMdnsHostname, NetworkMdnsLocalCache,
                            sizeof(NetworkMdnsLocalCache), NetworkMdnsPeerCache,
                            sizeof(NetworkMdnsPeerCache), NX_NULL);
    if (NX_MDNS_SUCCESS != status)
    {
        LOG_ERR("[Network] nx_mdns_create failed (status %u)",
                (unsigned int)status);
        return;
    }
    NetworkMdnsCreated = true;
    NetworkMdnsLinkUp  = true;

    (void)NetworkMdns_Register();
}

/**
 * @brief Remove the mDNS service and disable the responder on this interface.
 */
static void NetworkMdns_Stop(void)
{
    if (!NetworkMdnsRunning)
    {
        return;
    }

    (void)nx_mdns_service_delete(&NetworkMdns, (UCHAR*)NetworkMdnsHostname,
                                 (UCHAR*)NETWORK_MDNS_SERVICE_TYPE, NX_NULL);
    (void)nx_mdns_disable(&NetworkMdns, 0U);
    NetworkMdnsRunning = false;
    LOG_INF("[Network] mDNS service removed (link down)");
}

/**
 * @brief Stop on link-down, re-register on link-up.
 *
 * Runs on each link-monitor tick. Acts only on link state changes.
 */
static void NetworkMdns_Update(void)
{
    ULONG actual_status = 0UL;
    bool  link_up;

    link_up =
        (NX_SUCCESS == nx_ip_status_check(&NetX_IpInstance, NX_IP_LINK_ENABLED,
                                          &actual_status, TX_NO_WAIT));
    if (link_up == NetworkMdnsLinkUp)
    {
        return;
    }
    NetworkMdnsLinkUp = link_up;

    if (!link_up)
    {
        NetworkMdns_Stop();
    }
    else if (NetworkMdnsCreated && !NetworkMdnsRunning)
    {
        (void)NetworkMdns_Register();
    }
}
#endif

/* ========================================================================== */
/*                 Public Functions                                           */
/* ========================================================================== */

void AppTask_NetworkThread(ULONG pvParameters)
{
    ULONG actual_status = 0UL;
    ULONG address       = 0UL;
    ULONG netmask       = 0UL;
    UINT  netxApiStatus;
    bool  bound = false;

    (void)pvParameters;

    LOG_INF("[Network] thread started");

#if CMAKE_ENABLE_DHCP
    /* nx_dhcp_start() must run in thread context (NetX Duo rejects it from
     * tx_application_define). This thread owns the DHCP client lifecycle. */
    netxApiStatus = nx_dhcp_start(&NetX_DhcpClient);
    if (NX_SUCCESS != netxApiStatus)
    {
        LOG_ERR("[Network] nx_dhcp_start failed (status %u)",
                (unsigned int)netxApiStatus);
    }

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
    /* Static IP was already set by nx_ip_create() in tx_application_define().
     */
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

    /* Release the init barrier: every other app thread waits on
     * APPTASK_ALL_TASK_EVENT_MASK, which includes this bit. Without this
     * set they never proceed past startup. */
    (void)tx_event_flags_set(&AppTask_TaskInitDoneEvent,
                             APPTASK_NETWORK_TASK_EVENT_MASK, TX_OR);

#if CMAKE_ENABLE_SNTP
    /* Start SNTP now that the address is up. */
    NetworkSntp_Start();
#endif

#if CMAKE_ENABLE_MDNS
    /* Start mDNS now that the address is up. */
    NetworkMdns_Start();
#endif

    /* Update LCD only after the address is known. */
    /* The LCD takes a dotted-quad string; formatting is kept local. */

    /* Link monitoring: report cable/link changes periodically. */
    for (;;)
    {
        HAL_IWDG_Refresh(&hiwdg);
#if CMAKE_ENABLE_MDNS
        NetworkMdns_Update();
#endif
        tx_thread_sleep(TX_MS_TO_TICKS(NETWORK_LINK_CHECK_MS));
    }
}
