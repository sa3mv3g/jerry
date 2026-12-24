/*
 * Copyright (c) 2026
 * All rights reserved.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "SEGGER_RTT.h"
#include "app_data_pool.h"
#include "app_log.h"
#include "app_main.h"
#include "app_tasks.h"
#include "bsp.h"
#include "bsp_i2c.h"
#include "digital_output.h"
#include "ip_specs.h"
#include "lcd_manager.h"
#include "network_sync.h"
#include "nx_api.h"
#include "nx_stm32_eth_driver.h"
#include "nxd_dhcp_client.h"
#include "rtc_manager.h"
#include "tx_api.h"
#ifdef CMAKE_ENABLE_I2C_DEVICE_SCAN
#include "i2c_scanner.h"
#endif

/* ========================================================================== */
/*                 Private Definitions and Macros                             */
/* ========================================================================== */

#define FATAL_FAULT_BLINK_ON_LOOPS  (600000U)  /* ~150 ms on  */
#define FATAL_FAULT_BLINK_OFF_LOOPS (600000U)  /* ~150 ms off */
#define FATAL_FAULT_BLINK_GAP_LOOPS (4000000U) /* ~1 s pause  */
#define APP_TASK_TX_TIMER_READY     (1U)
#define APP_TASK_TX_TIMER_NOT_READY (0U)

#define NX_APP_PACKET_PAYLOAD_SIZE (1536U)
#define NX_APP_PACKET_COUNT        (24U)
#define NX_APP_PACKET_POOL_SIZE \
    ((NX_APP_PACKET_PAYLOAD_SIZE + sizeof(NX_PACKET)) * NX_APP_PACKET_COUNT)
#define NX_APP_MEMORY_BUDGET_BYTES (40960U)

_Static_assert(NX_APP_PACKET_POOL_SIZE <= NX_APP_MEMORY_BUDGET_BYTES,
               "NetX packet pool exceeds the 40 KB budget");
_Static_assert(NX_APP_PACKET_COUNT >= (ETH_RX_DESC_CNT + 8U),
               "NetX packet pool must leave headroom above ETH RX descriptors");

#define NX_APP_IP_THREAD_STACK_SIZE (3072U)
#define NX_APP_IP_THREAD_PRIORITY   (1U)
#define NX_APP_ARP_CACHE_SIZE       (1024U)

/* ========================================================================== */
/*                 Private Typedefs                                           */
/* ========================================================================== */

/**
 * @brief Describes one application thread to be created at startup.
 */
typedef struct
{
    TX_THREAD*  tcb;  /**< ThreadX thread control block. */
    const char* name; /**< Thread name. */
    void (*entry_function)(ULONG);
    ULONG stack_size; /**< Thread stack size in bytes. */
    UINT  priority;   /**< Thread priority. */
} AppTask_ThreadDef_t;

/* ========================================================================== */
/*                 Private Function Prototype                                 */
/* ========================================================================== */

static void AppTask_StackErrorHook(TX_THREAD* threadPtr);
static void AppTask_FatalFaultBusyWait(volatile uint32_t loops);
static UINT AppTask_CreateThread(TX_BYTE_POOL*              pool,
                                 const AppTask_ThreadDef_t* def);

/* ========================================================================== */
/*                 Private Variable Declaration                               */
/* ========================================================================== */

UCHAR AppTask_MemoryPool[APPTASK_BYTE_POOL_SIZE] __attribute__((aligned(32)));
static UCHAR NetX_PacketPoolMemory[NX_APP_PACKET_POOL_SIZE]
    __attribute__((aligned(32)));
static ULONG NetX_IpThreadStack[NX_APP_IP_THREAD_STACK_SIZE / sizeof(ULONG)]
    __attribute__((aligned(32)));
static ULONG NetX_ArpCacheMemory[NX_APP_ARP_CACHE_SIZE / sizeof(ULONG)]
    __attribute__((aligned(32)));

#if CMAKE_ENABLE_DHCP
NX_DHCP NetX_DhcpClient __attribute__((aligned(32)));
#endif
static TX_BYTE_POOL AppTask_ThreadBytePool0;
static TX_THREAD    AppTask_LogThreadTCB;
static TX_THREAD    AppTask_ModbusThreadTCB;
static TX_THREAD    AppTask_FotaThreadTCB;
static TX_THREAD    AppTask_MonitorThreadTCB;
static TX_THREAD    AppTask_NetworkThreadTCB;
static TX_THREAD    AppTask_LcdManThreadTCB;

NX_IP                NetX_IpInstance;
NX_PACKET_POOL       NetX_PacketPool0;
TX_EVENT_FLAGS_GROUP AppTask_TaskInitDoneEvent;

static volatile uint8_t AppTask_TxTimerReady      = APP_TASK_TX_TIMER_NOT_READY;
static const AppTask_ThreadDef_t kAppThreadDefs[] = {
    {&AppTask_LogThreadTCB, "Log", AppTask_LogThread,
     APPTASK_LARGE_THREAD_STACK_SIZE, APPTASK_LOG_THREAD_PRIORITY},
    {&AppTask_ModbusThreadTCB, "Modbus", AppTask_ModbusThread,
     APPTASK_MODBUS_THREAD_STACK_SIZE, APPTASK_MODBUS_THREAD_PRIORITY},
    {&AppTask_FotaThreadTCB, "Fota", AppTask_FotaThread,
     APPTASK_DEFAULT_THREAD_STACK_SIZE, APPTASK_FOTA_THREAD_PRIORITY},
    {&AppTask_MonitorThreadTCB, "Monitor", AppTask_MonitorThread,
     APPTASK_MONITOR_THREAD_STACK_SIZE, APPTASK_MONITOR_THREAD_PRIORITY},
    {&AppTask_NetworkThreadTCB, "Network", AppTask_NetworkThread,
     APPTASK_LARGE_THREAD_STACK_SIZE, APPTASK_NETWORK_THREAD_PRIORITY},
    {&AppTask_LcdManThreadTCB, "LCDMan", AppTask_LcdManThread,
     APPTASK_LARGE_THREAD_STACK_SIZE, APPTASK_LCDMAN_THREAD_PRIORITY},
};

/* ========================================================================== */
/*                 Public Functions                                           */
/* ========================================================================== */

void tx_application_define(void* first_unused_memory)
{
    bool   isError = false;
    UINT   threadxApiStatus;
    UINT   netxApiStatus;
    size_t i;

    (void)first_unused_memory;

    AppTask_TxTimerReady = APP_TASK_TX_TIMER_READY;

    (void)tx_thread_stack_error_notify(AppTask_StackErrorHook);

    NetworkSync_Init();
    BSP_I2C_Controller_MutexInit();
    AppDataPool_MutexInit();
    if (!AppDataPool_Init())
    {
        LOG_ERR("[Main] DataPool initialization failed!");
    }

    char name1[]     = "Task Init Done Event Group.";
    threadxApiStatus = tx_event_flags_create(&AppTask_TaskInitDoneEvent, name1);
    isError          = ((UINT)TX_SUCCESS != threadxApiStatus);

    if (!isError)
    {
        char name2[] = "byte pool 0";
        threadxApiStatus =
            tx_byte_pool_create(&AppTask_ThreadBytePool0, name2,
                                AppTask_MemoryPool, APPTASK_BYTE_POOL_SIZE);
        isError = ((UINT)TX_SUCCESS != threadxApiStatus);
    }

    if (!isError)
    {
        nx_system_initialize();

        char name3[]  = "NetX Packet Pool";
        netxApiStatus = nx_packet_pool_create(
            &NetX_PacketPool0, name3, NX_APP_PACKET_PAYLOAD_SIZE,
            NetX_PacketPoolMemory, (ULONG)NX_APP_PACKET_POOL_SIZE);
        if ((UINT)NX_SUCCESS != netxApiStatus)
        {
            LOG_ERR("[Main] nx_packet_pool_create failed (status %u)",
                    (unsigned int)netxApiStatus);
            isError = true;
        }
    }

    if (!isError)
    {
#if CMAKE_ENABLE_DHCP
        ULONG initial_address = IP_ADDRESS(0, 0, 0, 0);
        ULONG initial_netmask = IP_ADDRESS(0, 0, 0, 0);
#else
        uint8_t dev_addr = BSP_GetDeviceAddress();
        ULONG   initial_address =
            IP_ADDRESS(STATIC_IP_ADDR0, STATIC_IP_ADDR1, STATIC_IP_ADDR2,
                       (STATIC_IP_ADDR3_BASE + (ULONG)dev_addr));
        ULONG initial_netmask = IP_ADDRESS(STATIC_NETMASK0, STATIC_NETMASK1,
                                           STATIC_NETMASK2, STATIC_NETMASK3);
#endif

        char name4[]  = "Jerry NetX IP Instance";
        netxApiStatus = nx_ip_create(
            &NetX_IpInstance, name4, initial_address, initial_netmask,
            &NetX_PacketPool0, nx_stm32_eth_driver, NetX_IpThreadStack,
            (ULONG)NX_APP_IP_THREAD_STACK_SIZE, NX_APP_IP_THREAD_PRIORITY);
        isError = ((UINT)NX_SUCCESS != netxApiStatus);
        if (isError)
        {
            LOG_ERR("[Main] nx_ip_create failed (status %u)",
                    (unsigned int)netxApiStatus);
        }

#if !CMAKE_ENABLE_DHCP
        if (!isError)
        {
            ULONG gateway = IP_ADDRESS(STATIC_GW_ADDR0, STATIC_GW_ADDR1,
                                       STATIC_GW_ADDR2, STATIC_GW_ADDR3);

            netxApiStatus =
                nx_ip_gateway_address_set(&NetX_IpInstance, gateway);
            isError = ((UINT)NX_SUCCESS != netxApiStatus);
            if (isError)
            {
                LOG_ERR("[Main] nx_ip_gateway_address_set failed (status %u)",
                        (unsigned int)netxApiStatus);
            }
        }
#endif

        if (!isError)
        {
            netxApiStatus = nx_arp_enable(&NetX_IpInstance, NetX_ArpCacheMemory,
                                          (ULONG)NX_APP_ARP_CACHE_SIZE);
            isError       = ((UINT)NX_SUCCESS != netxApiStatus);
            if (isError)
            {
                LOG_ERR("[Main] nx_arp_enable failed (status %u)",
                        (unsigned int)netxApiStatus);
            }
        }

        if (!isError)
        {
            netxApiStatus = nx_icmp_enable(&NetX_IpInstance);
            isError       = ((UINT)NX_SUCCESS != netxApiStatus);
            if (isError)
            {
                LOG_ERR("[Main] nx_icmp_enable failed (status %u)",
                        (unsigned int)netxApiStatus);
            }
        }

        if (!isError)
        {
            netxApiStatus = nx_udp_enable(&NetX_IpInstance);
            isError       = ((UINT)NX_SUCCESS != netxApiStatus);
            if (isError)
            {
                LOG_ERR("[Main] nx_udp_enable failed (status %u)",
                        (unsigned int)netxApiStatus);
            }
        }

        if (!isError)
        {
            netxApiStatus = nx_tcp_enable(&NetX_IpInstance);
            isError       = ((UINT)NX_SUCCESS != netxApiStatus);
            if (isError)
            {
                LOG_ERR("[Main] nx_tcp_enable failed (status %u)",
                        (unsigned int)netxApiStatus);
            }
        }

#if CMAKE_ENABLE_DHCP
        if (!isError)
        {
            char name5[] = "Jerry DHCP Client";
            netxApiStatus =
                nx_dhcp_create(&NetX_DhcpClient, &NetX_IpInstance, name5);
            isError = ((UINT)NX_SUCCESS != netxApiStatus);
            if (isError)
            {
                LOG_ERR("[Main] nx_dhcp_create failed (status %u)",
                        (unsigned int)netxApiStatus);
            }
        }

        if (!isError)
        {
            netxApiStatus =
                nx_dhcp_packet_pool_set(&NetX_DhcpClient, &NetX_PacketPool0);
            isError = ((UINT)NX_SUCCESS != netxApiStatus);
            if (isError)
            {
                LOG_ERR("[Main] nx_dhcp_packet_pool_set failed (status %u)",
                        (unsigned int)netxApiStatus);
            }
        }
        LOG_INF("[Main] NetX IP init done; bind handled by Network thread");
#endif
    }

    if (!isError)
    {
        for (i = 0U; i < (sizeof(kAppThreadDefs) / sizeof(kAppThreadDefs[0]));
             i++)
        {
            threadxApiStatus = AppTask_CreateThread(&AppTask_ThreadBytePool0,
                                                    &kAppThreadDefs[i]);
            if ((UINT)TX_SUCCESS != threadxApiStatus)
            {
                isError = true;
            }
        }
    }

    if (!isError)
    {
        (void)tx_event_flags_set(&AppTask_TaskInitDoneEvent,
                                 APPTASK_MAIN_TASK_EVENT_MASK, TX_OR);
    }
    else
    {
        LOG_ERR(
            "[Main] tx_application_define failed to fully initialize "
            "application resources/threads");
    }
}

/* Main Entry Point */
int main(void)
{
    /* Relocate Vector Table to RAM so we can inject the RTT Control Block */
    {
#if defined(__ICCARM__)
#pragma data_alignment = 1024
#elif defined(__CC_ARM) || defined(__ARMCC_VERSION)
        __attribute__((aligned(1024)))
#elif defined(__GNUC__)
        __attribute__((aligned(1024)))
#endif
        static uint32_t ram_vector_table[256];

        const uint32_t* flash_vector_table = (const uint32_t*)SCB->VTOR;
        for (int i = 0; i < 256; i++)
        {
            ram_vector_table[i] = flash_vector_table[i];
        }

        /* Inject RTT Control Block address at offset 0x20 (Word 8) */
        ram_vector_table[8] = (uint32_t)&_SEGGER_RTT + 2U;

        /* Activate RAM Vector Table */
        SCB->VTOR = (uint32_t)ram_vector_table;
    }

    /* Initialize Logging */
    AppLog_Init();

    /* Initialize Hardware (BSP) */
    (void)BSP_Init();

#ifdef CMAKE_ENABLE_I2C_DEVICE_SCAN
    I2C_ScanBus();
#endif

    SCB->SHCSR |= SCB_SHCSR_USGFAULTENA_Msk;

    tx_kernel_enter();

    while (1)
    {
        /* Infinite loop */
    }
    return 0;
}

extern void _tx_timer_interrupt(void);

void BSP_TickHook(void)
{
    if (APP_TASK_TX_TIMER_NOT_READY != AppTask_TxTimerReady)
    {
        _tx_timer_interrupt();
    }
}

/* ========================================================================== */
/*                 Private Functions                                          */
/* ========================================================================== */

static UINT AppTask_CreateThread(TX_BYTE_POOL*              pool,
                                 const AppTask_ThreadDef_t* def)
{
    UINT  threadxApiStatus;
    CHAR* pointer = TX_NULL;

    threadxApiStatus =
        tx_byte_allocate(pool, (VOID**)&pointer, def->stack_size, TX_NO_WAIT);

    if ((UINT)TX_SUCCESS == threadxApiStatus)
    {
        CHAR thread_name[16];
        (void)snprintf(thread_name, sizeof(thread_name), "%s", def->name);

        threadxApiStatus = tx_thread_create(
            def->tcb, thread_name, def->entry_function, 0, pointer,
            def->stack_size, def->priority, def->priority,
            APPTASK_DEFAULT_TIME_SLICE_TICKS, TX_AUTO_START);
    }

    if ((UINT)TX_SUCCESS != threadxApiStatus)
    {
        (void)printf("failed to create %s thread\r\n", def->name);
    }

    return threadxApiStatus;
}

static void AppTask_StackErrorHook(TX_THREAD* threadPtr)
{
    (void)threadPtr;

    (void)BSP_LED_Init(LED_RED);

    for (;;)
    {
        for (uint32_t blink = 0U; blink < 3U; blink++)
        {
            (void)BSP_LED_On(LED_RED);
            AppTask_FatalFaultBusyWait(FATAL_FAULT_BLINK_ON_LOOPS);
            (void)BSP_LED_Off(LED_RED);
            AppTask_FatalFaultBusyWait(FATAL_FAULT_BLINK_OFF_LOOPS);
        }
        AppTask_FatalFaultBusyWait(FATAL_FAULT_BLINK_GAP_LOOPS);
    }
}

static void AppTask_FatalFaultBusyWait(volatile uint32_t loops)
{
    uint32_t remaining = loops;
    while (remaining > 0U)
    {
        remaining--;
    }
}
