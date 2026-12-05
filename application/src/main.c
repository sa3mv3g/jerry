
/*
 * Copyright (c) 2026
 * All rights reserved.
 */

#include <stdbool.h>
#include <stdint.h>

#include "SEGGER_RTT.h"
#include "app_log.h"
#include "app_tasks.h"
#include "bsp.h"
#include "digital_output.h"
#include "ip_specs.h"
#include "jerry_device_registers.h"
#include "lcd_manager.h"
#include "network_sync.h"
#include "nx_api.h"
#include "nx_stm32_eth_driver.h"
#include "nxd_dhcp_client.h"
#include "register_lock.h"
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

/*
 * NetX Duo packet pool sizing (16 KB total budget for this increment):
 *   payload size   = 1536 B  (>= ETH RxBuffLen 1524; matches the reference
 *                             DEFAULT_PAYLOAD_SIZE)
 *   per-packet     = 1536 + sizeof(NX_PACKET)  (sizeof is compiler/config
 *                    dependent, so it is not hardcoded here)
 *   packet count   = 9
 *   pool size      = 9 * (1536 + sizeof(NX_PACKET)) bytes
 *                    The _Static_assert below enforces <= 16384 B at build
 * time. byte pool      = none. nx_stm32_eth_driver.c never calls
 * tx_byte_allocate, so no NetX byte pool is created in this increment.
 */
#define NX_APP_PACKET_PAYLOAD_SIZE (1536U)
#define NX_APP_PACKET_COUNT        (9U)
#define NX_APP_PACKET_POOL_SIZE \
    ((NX_APP_PACKET_PAYLOAD_SIZE + sizeof(NX_PACKET)) * NX_APP_PACKET_COUNT)
#define NX_APP_MEMORY_BUDGET_BYTES (16384U)

_Static_assert(NX_APP_PACKET_POOL_SIZE <= NX_APP_MEMORY_BUDGET_BYTES,
               "NetX packet pool exceeds the 16 KB budget");

/*
 * NetX IP instance sizing. These are ThreadX stacks and NetX caches, NOT part
 * of the 16 KB packet-pool budget above.
 *   IP helper thread stack = 2048 B, per migration plan sec. 3.1. The helper
 *     thread runs driver deferred-event processing and periodic NetX timers.
 *   IP helper thread priority = 1, equal to APPTASK_DEFAULT_THREAD_PRIORITY
 *     used by the application threads. Not verified against the NetX
 *     internal-thread requirements; tune on hardware if needed.
 *   ARP cache = 1024 B, per migration plan sec. 3.1 (small single-segment
 *     LAN). The exact entry count depends on sizeof(NX_ARP), which was not
 *     verified against the fetched headers.
 */
#define NX_APP_IP_THREAD_STACK_SIZE (2048U)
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
    TX_THREAD* tcb;  /**< ThreadX thread control block. */
    CHAR*      name; /**< Thread name (used for both tx_thread_create and the
                        failure message). */
    void (*entry_function)(ULONG);
} AppTask_ThreadDef_t;

/* ========================================================================== */
/*                 Private Function Prototype                                 */
/* ========================================================================== */

static void AppTask_StackErrorHook(TX_THREAD* threadPtr);

/**
 * @brief Crude blocking busy-wait used by the fatal-fault LED indicator.
 *
 * Must not depend on the scheduler or SysTick (it runs with interrupts
 * disabled from a fault hook). The iteration count is approximate; the LED
 * *cadence*, not exact timing, identifies the fault.
 *
 * @param loops Number of empty loop iterations to spin.
 */
static void AppTask_FatalFaultBusyWait(volatile uint32_t loops);

/**
 * @brief Allocate a stack from the shared byte pool and create one
 *        application thread, printing a diagnostic on failure.
 *
 * @param pool Byte pool to allocate the ThreadX-managed stack from.
 * @param def  Thread definition (TCB, name, entry_function argument).
 * @return ThreadX status code (TX_SUCCESS on success).
 */
static UINT AppTask_CreateThread(TX_BYTE_POOL*              pool,
                                 const AppTask_ThreadDef_t* def);

/* ========================================================================== */
/*                 Private Variable Declaration                               */
/* ========================================================================== */

TX_EVENT_FLAGS_GROUP AppTask_TaskInitDoneEvent;
UCHAR                AppTask_MemoryPool[APPTASK_BYTE_POOL_SIZE];
/* Packet pool control block and its backing memory. 32-byte aligned to match
 * the ETH DMA / cache-maintenance granularity used by nx_stm32_eth_driver.h. */
NX_PACKET_POOL NetX_PacketPool0;
UCHAR          NetX_PacketPoolMemory[NX_APP_PACKET_POOL_SIZE]
    __attribute__((aligned(32)));
/* NetX IP instance, its ThreadX-managed helper thread stack, and its ARP
 * cache memory. Stacks and caches are ULONG arrays for word alignment. */
NX_IP        NetX_IpInstance;
static ULONG NetX_IpThreadStack[NX_APP_IP_THREAD_STACK_SIZE / sizeof(ULONG)];
static ULONG NetX_ArpCacheMemory[NX_APP_ARP_CACHE_SIZE / sizeof(ULONG)];
#if CMAKE_ENABLE_DHCP
/* DHCP client control block. Its internal thread stack is part of the struct
 * (NX_DHCP_THREAD_STACK_SIZE), so no extra memory is allocated here. */
static NX_DHCP NetX_DhcpClient;
#endif
TX_BYTE_POOL AppTask_ThreadBytePool0;
TX_THREAD    AppTask_MainThreadTCB;
TX_THREAD    AppTask_LogThreadTCB;
TX_THREAD    AppTask_ModbusThreadTCB;
TX_THREAD    AppTask_FotaThreadTCB;
TX_THREAD    AppTask_MonitorThreadTCB;
TX_THREAD    AppTask_NetworkThreadTCB;
TX_THREAD    AppTask_LcdManThreadTCB;

static const AppTask_ThreadDef_t kAppThreadDefs[] = {
    {&AppTask_LogThreadTCB, "Log", AppTask_LogThread},
    {&AppTask_ModbusThreadTCB, "Modbus", AppTask_ModbusThread},
    {&AppTask_FotaThreadTCB, "Fota", AppTask_FotaThread},
    {&AppTask_MonitorThreadTCB, "Monitor", AppTask_MonitorThread},
    {&AppTask_NetworkThreadTCB, "Network", AppTask_NetworkThread},
    {&AppTask_LcdManThreadTCB, "LCDMan", AppTask_LcdManThread},
};

/* ========================================================================== */
/*                 Public Functions                                           */
/* ========================================================================== */

void configureTimerForRunTimeStats(void) { /* no config need */ }

unsigned long getRunTimeCounterValue(void) { return HAL_GetTick(); }

void tx_application_define(void* first_unused_memory)
{
    bool   isError = false;
    UINT   threadxApiStatus;
    UINT   netxApiStatus;
    size_t i;

    (void)first_unused_memory;

    tx_thread_stack_error_notify(AppTask_StackErrorHook);

    threadxApiStatus = tx_event_flags_create(&AppTask_TaskInitDoneEvent,
                                             "Task Init Done Event Group.");
    isError          = (TX_SUCCESS != threadxApiStatus);

    if (!isError)
    {
        threadxApiStatus =
            tx_byte_pool_create(&AppTask_ThreadBytePool0, "byte pool 0",
                                AppTask_MemoryPool, APPTASK_BYTE_POOL_SIZE);
        isError = (TX_SUCCESS != threadxApiStatus);
    }

    if (!isError)
    {
        /* NetX Duo core init must run before any NetX object is created. */
        nx_system_initialize();

        netxApiStatus = nx_packet_pool_create(
            &NetX_PacketPool0, "NetX Packet Pool", NX_APP_PACKET_PAYLOAD_SIZE,
            NetX_PacketPoolMemory, (ULONG)NX_APP_PACKET_POOL_SIZE);
        if (NX_SUCCESS != netxApiStatus)
        {
            LOG_ERR("[Main] nx_packet_pool_create failed (status %u)",
                    (unsigned int)netxApiStatus);
            isError = true;
        }
    }

    if (!isError)
    {
#if CMAKE_ENABLE_DHCP
        /* DHCP: the IP instance starts at 0.0.0.0; DHCP assigns the real
         * address, mask and gateway after nx_dhcp_start(). */
        ULONG initial_address = IP_ADDRESS(0, 0, 0, 0);
        ULONG initial_netmask = IP_ADDRESS(0, 0, 0, 0);
#else
        /* Static IP: base address + per-device DEVADDR (0-15). */
        uint8_t dev_addr = BSP_GetDeviceAddress();
        ULONG   initial_address =
            IP_ADDRESS(STATIC_IP_ADDR0, STATIC_IP_ADDR1, STATIC_IP_ADDR2,
                       (STATIC_IP_ADDR3_BASE + dev_addr));
        ULONG initial_netmask = IP_ADDRESS(STATIC_NETMASK0, STATIC_NETMASK1,
                                           STATIC_NETMASK2, STATIC_NETMASK3);
#endif

        netxApiStatus = nx_ip_create(
            &NetX_IpInstance, "Jerry NetX IP Instance", initial_address,
            initial_netmask, &NetX_PacketPool0, nx_stm32_eth_driver,
            NetX_IpThreadStack, (ULONG)NX_APP_IP_THREAD_STACK_SIZE,
            NX_APP_IP_THREAD_PRIORITY);
        isError = (NX_SUCCESS != netxApiStatus);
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
            isError = (NX_SUCCESS != netxApiStatus);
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
            isError       = (NX_SUCCESS != netxApiStatus);
            if (isError)
            {
                LOG_ERR("[Main] nx_arp_enable failed (status %u)",
                        (unsigned int)netxApiStatus);
            }
        }

        if (!isError)
        {
            netxApiStatus = nx_icmp_enable(&NetX_IpInstance);
            isError       = (NX_SUCCESS != netxApiStatus);
            if (isError)
            {
                LOG_ERR("[Main] nx_icmp_enable failed (status %u)",
                        (unsigned int)netxApiStatus);
            }
        }

        /* UDP and TCP are needed in both DHCP and static-IP builds (syslog,
         * Modbus TCP), so these calls live in the common path. */
        if (!isError)
        {
            netxApiStatus = nx_udp_enable(&NetX_IpInstance);
            isError       = (NX_SUCCESS != netxApiStatus);
            if (isError)
            {
                LOG_ERR("[Main] nx_udp_enable failed (status %u)",
                        (unsigned int)netxApiStatus);
            }
        }

        if (!isError)
        {
            netxApiStatus = nx_tcp_enable(&NetX_IpInstance);
            isError       = (NX_SUCCESS != netxApiStatus);
            if (isError)
            {
                LOG_ERR("[Main] nx_tcp_enable failed (status %u)",
                        (unsigned int)netxApiStatus);
            }
        }

#if CMAKE_ENABLE_DHCP
        if (!isError)
        {
            netxApiStatus = nx_dhcp_create(&NetX_DhcpClient, &NetX_IpInstance,
                                           "Jerry DHCP Client");
            isError       = (NX_SUCCESS != netxApiStatus);
            if (isError)
            {
                LOG_ERR("[Main] nx_dhcp_create failed (status %u)",
                        (unsigned int)netxApiStatus);
            }
        }

        if (!isError)
        {
            netxApiStatus = nx_dhcp_start(&NetX_DhcpClient);
            isError       = (NX_SUCCESS != netxApiStatus);
            if (isError)
            {
                LOG_ERR("[Main] nx_dhcp_start failed (status %u)",
                        (unsigned int)netxApiStatus);
            }
        }

        /* DHCP bind is awaited by AppTask_NetworkThread, not here: blocking
         * init would stall creation of every application thread. */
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
            if (TX_SUCCESS != threadxApiStatus)
            {
                isError = true;
            }
        }
    }

    if (!isError)
    {
        ULONG actual_flags = 0UL;

        (void)tx_event_flags_set(&AppTask_TaskInitDoneEvent,
                                 APPTASK_MAIN_TASK_EVENT_MASK, TX_OR);
        (void)tx_event_flags_get(&AppTask_TaskInitDoneEvent,
                                 APPTASK_ALL_TASK_EVENT_MASK, TX_AND,
                                 &actual_flags, TX_WAIT_FOREVER);

        DigitalOutput_Init();
        DigitalOutput_SyncLcd();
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
        /* Must be 1024-byte aligned for Cortex-M33 with 150+ IRQs */
#if defined(__ICCARM__)
#pragma data_alignment = 1024
#elif defined(__CC_ARM) || defined(__ARMCC_VERSION)
        __attribute__((aligned(1024)))
#elif defined(__GNUC__)
        __attribute__((aligned(1024)))
#endif
        static uint32_t ram_vector_table[256];

        uint32_t* flash_vector_table = (uint32_t*)SCB->VTOR;
        for (int i = 0; i < 256; i++)
        {
            ram_vector_table[i] = flash_vector_table[i];
        }

        /* Inject RTT Control Block address at offset 0x20 (Word 8) */
        extern SEGGER_RTT_CB _SEGGER_RTT;
        ram_vector_table[8] = (uint32_t)&_SEGGER_RTT + 2;

        /* Activate RAM Vector Table */
        SCB->VTOR = (uint32_t)ram_vector_table;
    }

    NetworkSync_Init();

    /* Initialize Logging */
    AppLog_Init();

    /* Initialize Hardware (BSP) */
    BSP_Init();

#ifdef CMAKE_ENABLE_I2C_DEVICE_SCAN
    /* Scan I2C bus for connected devices (optional feature) */
    I2C_ScanBus();
#endif

    tx_kernel_enter();

    /* Should never reach here */
    while (1)
    {
        /* Infinite loop */
    }
    return 0;
}
/* ThreadX port timer entry point (not exposed in tx_api.h). */
extern void _tx_timer_interrupt(void);

/* Strong implementation of the BSP tick hook (overrides the HAL TIM6 path).
   Called from HAL_TIM_PeriodElapsedCallback on every TIM6 period.  */
void BSP_TickHook(void) { _tx_timer_interrupt(); }

/* ========================================================================== */
/*                 Private Functions                                          */
/* ========================================================================== */

static UINT AppTask_CreateThread(TX_BYTE_POOL*              pool,
                                 const AppTask_ThreadDef_t* def)
{
    UINT  threadxApiStatus;
    CHAR* pointer = TX_NULL;

    threadxApiStatus = tx_byte_allocate(
        pool, (VOID**)&pointer, APPTASK_DEFAULT_THREAD_STACK_SIZE, TX_NO_WAIT);

    if (TX_SUCCESS == threadxApiStatus)
    {
        threadxApiStatus = tx_thread_create(
            def->tcb, def->name, def->entry_function, 0, pointer,
            APPTASK_DEFAULT_THREAD_STACK_SIZE, APPTASK_DEFAULT_THREAD_PRIORITY,
            APPTASK_DEFAULT_THREAD_PREEMPT_THRESH, TX_NO_TIME_SLICE,
            TX_AUTO_START);
    }

    if (TX_SUCCESS != threadxApiStatus)
    {
        printf("failed to create %s thread\r\n", def->name);
    }

    return threadxApiStatus;
}

static void AppTask_StackErrorHook(TX_THREAD* threadPtr)
{
    (void)threadPtr;

    /* Defensive: ensure the LED GPIO is configured even if init never ran. */
    (void)BSP_LED_Init(LED_RED);

    for (;;)
    {
        /* 3 fast blinks ... */
        for (uint32_t blink = 0U; blink < 3U; blink++)
        {
            (void)BSP_LED_On(LED_RED);
            AppTask_FatalFaultBusyWait(FATAL_FAULT_BLINK_ON_LOOPS);
            (void)BSP_LED_Off(LED_RED);
            AppTask_FatalFaultBusyWait(FATAL_FAULT_BLINK_OFF_LOOPS);
        }
        /* ... then a long pause, repeat forever. */
        AppTask_FatalFaultBusyWait(FATAL_FAULT_BLINK_GAP_LOOPS);
    }
}

static void AppTask_FatalFaultBusyWait(volatile uint32_t loops)
{
    while (loops > 0U)
    {
        loops--;
    }
}
