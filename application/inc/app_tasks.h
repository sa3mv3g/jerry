/*
 * Copyright (c) 2026
 * All rights reserved.
 */

#ifndef APP_TASKS_H
#define APP_TASKS_H

#include "tx_api.h"

#define STR(x)  #x
#define XSTR(x) STR(x)

#define TX_MS_TO_TICKS(ms) (((ms) * TX_TIMER_TICKS_PER_SECOND) / 1000U)

#define APPTASK_LOGGING_TASK_EVENT_ID   (0U)
#define APPTASK_MODBUS_TASK_EVENT_ID    (1U)
#define APPTASK_FOTA_TASK_EVENT_ID      (2U)
#define APPTASK_MONITOR_TASK_EVENT_ID   (3U)
#define APPTASK_NETWORK_TASK_EVENT_ID   (4U)
#define APPTASK_LCDMANAGE_TASK_EVENT_ID (5U)
#define APPTASK_MAIN_TASK_EVENT_ID      (6U)

#define APPTASK_LOGGING_TASK_EVENT_MASK (1U << APPTASK_LOGGING_TASK_EVENT_ID)
#define APPTASK_MODBUS_TASK_EVENT_MASK  (1U << APPTASK_MODBUS_TASK_EVENT_ID)
#define APPTASK_FOTA_TASK_EVENT_MASK    (1U << APPTASK_FOTA_TASK_EVENT_ID)
#define APPTASK_MONITOR_TASK_EVENT_MASK (1U << APPTASK_MONITOR_TASK_EVENT_ID)
#define APPTASK_NETWORK_TASK_EVENT_MASK (1U << APPTASK_NETWORK_TASK_EVENT_ID)
#define APPTASK_MAIN_TASK_EVENT_MASK    (1U << APPTASK_MAIN_TASK_EVENT_ID)
#define APPTASK_LCDMANAGE_TASK_EVENT_MASK \
    (1U << APPTASK_LCDMANAGE_TASK_EVENT_ID)

#define APPTASK_ALL_TASK_EVENT_MASK                                        \
    (APPTASK_LOGGING_TASK_EVENT_MASK | APPTASK_MODBUS_TASK_EVENT_MASK |    \
     APPTASK_FOTA_TASK_EVENT_MASK | APPTASK_MONITOR_TASK_EVENT_MASK |      \
     APPTASK_NETWORK_TASK_EVENT_MASK | APPTASK_LCDMANAGE_TASK_EVENT_MASK | \
     APPTASK_MAIN_TASK_EVENT_MASK)

/* ThreadX stack sizes are in BYTES.
 * Optimized stack size tiers (target <= 65% worst-case Debug -O0 static bound
 * including 204 B Cortex-M33 FP context):
 *   - Fota (default): 1536U (1.5 KB; static 732 B = 47.7%, live 524 B)
 *   - Log, Network, LCDMan, Monitor: 2560U (2.5 KB; static 1408–1520 B = 55–59%, live 924–1156 B)
 *   - Modbus: 3072U (3 KB; static 1848 B = 60.2%, live 1320 B)
 * Byte pool holds all 6 app stacks (14,848 B) + ~96 B metadata, leaving ~1.4 KB spare.
 * Saves 8 KB RAM vs 24 KB. */
#define APPTASK_BYTE_POOL_SIZE                (16U * 1024U)
#define APPTASK_DEFAULT_THREAD_STACK_SIZE     (1536U)
#define APPTASK_LARGE_THREAD_STACK_SIZE       (2560U)
#define APPTASK_MONITOR_THREAD_STACK_SIZE     (2560U)
#define APPTASK_MODBUS_THREAD_STACK_SIZE      (3072U)

/* ThreadX thread priorities (lower number = higher priority; 0 = System Timer, 1 = NetX IP Helper). */
#define APPTASK_MODBUS_THREAD_PRIORITY        (2U)
#define APPTASK_NETWORK_THREAD_PRIORITY       (4U)
#define APPTASK_LCDMAN_THREAD_PRIORITY        (6U)
#define APPTASK_MONITOR_THREAD_PRIORITY       (8U)
#define APPTASK_LOG_THREAD_PRIORITY           (10U)
#define APPTASK_FOTA_THREAD_PRIORITY          (12U)

/* 10 ms round-robin time slice for equal-priority threads. */
#define APPTASK_DEFAULT_TIME_SLICE_TICKS      TX_MS_TO_TICKS(10U)

extern TX_EVENT_FLAGS_GROUP AppTask_TaskInitDoneEvent;
extern UCHAR                AppTask_MemoryPool[APPTASK_BYTE_POOL_SIZE];

/* Task Function Prototypes */
void AppTask_LogThread(ULONG pvParameters);
void AppTask_ModbusThread(ULONG pvParameters);
void AppTask_FotaThread(ULONG pvParameters);
void AppTask_MonitorThread(ULONG pvParameters);
void AppTask_NetworkThread(ULONG pvParameters);
void AppTask_LcdManThread(ULONG pvParameters);

#endif /* APP_TASKS_H */
