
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
#include "jerry_device_registers.h"
#include "lcd_manager.h"
#include "register_lock.h"
#include "rtc_manager.h"
#include "tx_api.h"
#ifdef CMAKE_ENABLE_I2C_DEVICE_SCAN
#include "i2c_scanner.h"
#endif
/* LwIP includes for memory stats */
#include "lwip/mem.h"
#include "lwip/memp.h"
#include "lwip/stats.h"
#include "network_sync.h"

/* ========================================================================== */
/*                 Private Definitions and Macros                             */
/* ========================================================================== */

#define FATAL_FAULT_BLINK_ON_LOOPS  (600000U)  /* ~150 ms on  */
#define FATAL_FAULT_BLINK_OFF_LOOPS (600000U)  /* ~150 ms off */
#define FATAL_FAULT_BLINK_GAP_LOOPS (4000000U) /* ~1 s pause  */

/* ========================================================================== */
/*                 Private Typedefs                                           */
/* ========================================================================== */

/**
 * @brief Describes one application thread to be created at startup.
 */
typedef struct
{
    TX_THREAD*  tcb;  /**< ThreadX thread control block. */
    const CHAR* name; /**< Thread name (used for both tx_thread_create and the
                         failure message). */
    VOID (*entry_function)(ULONG)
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
                                 const AppTask_ThreadDef_t* def)

#if LWIP_STATS
void print_lwip_memory_stats(void);
bool check_lwip_memory_critical(void);
#endif
void print_task_stack_usage(void);

/* ========================================================================== */
/*                 Private Variable Declaration                               */
/* ========================================================================== */

TX_EVENT_FLAGS_GROUP AppTask_TaskInitDoneEvent;
UCHAR                AppTask_MemoryPool[APPTASK_BYTE_POOL_SIZE];
TX_BYTE_POOL         AppTask_ThreadBytePool0;
TX_THREAD            AppTask_MainThreadTCB;
TX_THREAD            AppTask_LogThreadTCB;
TX_THREAD            AppTask_ModbusThreadTCB;
TX_THREAD            AppTask_FotaThreadTCB;
TX_THREAD            AppTask_MonitorThreadTCB;
TX_THREAD            AppTask_TcpEchoThreadTCB;
TX_THREAD            AppTask_LcdManThreadTCB;

static const AppTask_ThreadDef_t kAppThreadDefs[] = {
    {&AppTask_LogThreadTCB, "Log", AppTask_LogThread},
    {&AppTask_ModbusThreadTCB, "Modbus", AppTask_ModbusThread},
    {&AppTask_FotaThreadTCB, "Fota", AppTask_FotaThread},
    {&AppTask_MonitorThreadTCB, "Monitor", AppTask_MonitorThread},
    {&AppTask_TcpEchoThreadTCB, "TcpEcho", AppTask_TcpEchoThread},
    {&AppTask_LcdManThreadTCB, "LCDMan", AppTask_LcdManThread},
};

/* ========================================================================== */
/*                 Public Functions                                           */
/* ========================================================================== */

void          configureTimerForRunTimeStats(void) { /* no config need */ }

unsigned long getRunTimeCounterValue(void) { return HAL_GetTick(); }

#if LWIP_STATS
/**
 * @brief Print LwIP memory statistics
 *
 * Call this function periodically or when debugging memory issues.
 */
void print_lwip_memory_stats(void)
{
    LOG_INF("=== LwIP Memory Statistics ===");

#if MEM_STATS
    LOG_INF("Heap Memory:");
    LOG_INF("  Available: %u bytes", (unsigned int)lwip_stats.mem.avail);
    LOG_INF("  Used:      %u bytes", (unsigned int)lwip_stats.mem.used);
    LOG_INF("  Max Used:  %u bytes", (unsigned int)lwip_stats.mem.max);
    LOG_INF("  Errors:    %u", (unsigned int)lwip_stats.mem.err);
    if (lwip_stats.mem.err > 0)
    {
        LOG_INF("  !!! MEMORY ALLOCATION ERRORS DETECTED !!!");
    }
#endif

#if MEMP_STATS
    LOG_INF("\nMemory Pools:");

    /* PBUF pool - check for NULL before accessing */
    if (lwip_stats.memp[MEMP_PBUF] != NULL)
    {
        LOG_INF("  PBUF Pool:");
        LOG_INF("    Available: %u",
                (unsigned int)lwip_stats.memp[MEMP_PBUF]->avail);
        LOG_INF("    Used:      %u",
                (unsigned int)lwip_stats.memp[MEMP_PBUF]->used);
        LOG_INF("    Max Used:  %u",
                (unsigned int)lwip_stats.memp[MEMP_PBUF]->max);
        LOG_INF("    Errors:    %u",
                (unsigned int)lwip_stats.memp[MEMP_PBUF]->err);
    }

    /* TCP_SEG pool - critical for diagnosing memory leaks with NETCONN_COPY */
    if (lwip_stats.memp[MEMP_TCP_SEG] != NULL)
    {
        LOG_INF("  TCP_SEG Pool:");
        LOG_INF("    Available: %u",
                (unsigned int)lwip_stats.memp[MEMP_TCP_SEG]->avail);
        LOG_INF("    Used:      %u",
                (unsigned int)lwip_stats.memp[MEMP_TCP_SEG]->used);
        LOG_INF("    Max Used:  %u",
                (unsigned int)lwip_stats.memp[MEMP_TCP_SEG]->max);
        LOG_INF("    Errors:    %u",
                (unsigned int)lwip_stats.memp[MEMP_TCP_SEG]->err);
    }

    /* TCP PCB pool - check for NULL before accessing */
    if (lwip_stats.memp[MEMP_TCP_PCB] != NULL)
    {
        LOG_INF("  TCP_PCB Pool:");
        LOG_INF("    Available: %u",
                (unsigned int)lwip_stats.memp[MEMP_TCP_PCB]->avail);
        LOG_INF("    Used:      %u",
                (unsigned int)lwip_stats.memp[MEMP_TCP_PCB]->used);
        LOG_INF("    Max Used:  %u",
                (unsigned int)lwip_stats.memp[MEMP_TCP_PCB]->max);
        LOG_INF("    Errors:    %u",
                (unsigned int)lwip_stats.memp[MEMP_TCP_PCB]->err);
    }

    /* NETCONN pool - check for NULL before accessing */
    if (lwip_stats.memp[MEMP_NETCONN] != NULL)
    {
        LOG_INF("  NETCONN Pool:");
        LOG_INF("    Available: %u",
                (unsigned int)lwip_stats.memp[MEMP_NETCONN]->avail);
        LOG_INF("    Used:      %u",
                (unsigned int)lwip_stats.memp[MEMP_NETCONN]->used);
        LOG_INF("    Max Used:  %u",
                (unsigned int)lwip_stats.memp[MEMP_NETCONN]->max);
        LOG_INF("    Errors:    %u",
                (unsigned int)lwip_stats.memp[MEMP_NETCONN]->err);
    }

    /* Check for errors - with NULL checks and explicit parentheses (MISRA 12.1)
     */
    if (((lwip_stats.memp[MEMP_PBUF] != NULL) &&
         (lwip_stats.memp[MEMP_PBUF]->err > 0)) ||
        ((lwip_stats.memp[MEMP_TCP_SEG] != NULL) &&
         (lwip_stats.memp[MEMP_TCP_SEG]->err > 0)) ||
        ((lwip_stats.memp[MEMP_TCP_PCB] != NULL) &&
         (lwip_stats.memp[MEMP_TCP_PCB]->err > 0)) ||
        ((lwip_stats.memp[MEMP_NETCONN] != NULL) &&
         (lwip_stats.memp[MEMP_NETCONN]->err > 0)))
    {
        LOG_ERR("  !!! MEMORY POOL EXHAUSTION DETECTED !!!");
    }
#endif

    LOG_INF("==============================");
}

/**
 * @brief Check if LwIP memory is critically low
 * @return true if memory is critically low, false otherwise
 */
bool check_lwip_memory_critical(void)
{
    bool critical = false;

#if MEM_STATS
    /* Check if heap is more than 90% used */
    if (lwip_stats.mem.avail > 0)
    {
        uint32_t usage_percent =
            (lwip_stats.mem.used * 100U) / lwip_stats.mem.avail;
        if (usage_percent > 90U)
        {
            LOG_WRN("WARNING: LwIP heap usage at %u%%",
                    (unsigned int)usage_percent);
            critical = true;
        }
    }

    /* Check for allocation errors */
    if (lwip_stats.mem.err > 0)
    {
        LOG_ERR("ERROR: LwIP heap allocation errors: %u",
                (unsigned int)lwip_stats.mem.err);
        critical = true;
    }
#endif

#if MEMP_STATS
    /* Check PBUF pool - with NULL check and explicit parentheses (MISRA 12.1)
     */
    if ((lwip_stats.memp[MEMP_PBUF] != NULL) &&
        (lwip_stats.memp[MEMP_PBUF]->err > 0))
    {
        LOG_ERR("ERROR: PBUF pool exhausted %u times",
                (unsigned int)lwip_stats.memp[MEMP_PBUF]->err);
        critical = true;
    }

    /* Check TCP PCB pool - with NULL check and explicit parentheses
     * (MISRA 12.1) */
    if ((lwip_stats.memp[MEMP_TCP_PCB] != NULL) &&
        (lwip_stats.memp[MEMP_TCP_PCB]->err > 0))
    {
        LOG_ERR("ERROR: TCP_PCB pool exhausted %u times",
                (unsigned int)lwip_stats.memp[MEMP_TCP_PCB]->err);
        critical = true;
    }

    /* Check NETCONN pool - with NULL check and explicit parentheses
     * (MISRA 12.1) */
    if ((lwip_stats.memp[MEMP_NETCONN] != NULL) &&
        (lwip_stats.memp[MEMP_NETCONN]->err > 0))
    {
        LOG_ERR("ERROR: NETCONN pool exhausted %u times",
                (unsigned int)lwip_stats.memp[MEMP_NETCONN]->err);
        critical = true;
    }
#endif

    return critical;
}
#endif /* LWIP_STATS */

/**
 * @brief Print stack usage for all tasks
 *
 * Uses uxTaskGetStackHighWaterMark to show remaining stack space.
 * Lower values indicate higher stack usage.
 */
void print_task_stack_usage(void)
{
    LOG_INF("=== Task Stack Usage ===");
    LOG_INF("Task Name       Stack High Water Mark (words)");
    LOG_INF("------------------------------------------------");

    /* Get stack high water mark for each task */
    TaskHandle_t task_handles[] = {
        xMainTaskHandle,
        /* Add other task handles here if needed */
    };
    const char* task_names[] = {
        "Main",
    };

    for (size_t i = 0; i < (sizeof(task_handles) / sizeof(task_handles[0]));
         i++)
    {
        if (task_handles[i] != NULL)
        {
            UBaseType_t hwm = uxTaskGetStackHighWaterMark(task_handles[i]);
            LOG_INF("%-15s %u", task_names[i], (unsigned int)hwm);

            /* Warn if stack is getting low (less than 50 words remaining) */
            if (hwm < 50U)
            {
                LOG_INF("  !!! WARNING: Stack critically low !!!");
            }
        }
    }

    LOG_INF("================================================");
}

void tx_application_define(void* first_unused_memory)
{
    bool   isError = false;
    UINT   threadxApiStatus;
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
    volatile const char* threadName = threadPtr->tx_thread_name;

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