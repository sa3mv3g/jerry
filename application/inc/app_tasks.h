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
#define APPTASK_TCPECHO_TASK_EVENT_ID   (4U)
#define APPTASK_LCDMANAGE_TASK_EVENT_ID (5U)
#define APPTASK_MAIN_TASK_EVENT_ID      (6U)

#define APPTASK_LOGGING_TASK_EVENT_MASK (1U << APPTASK_LOGGING_TASK_EVENT_ID)
#define APPTASK_MODBUS_TASK_EVENT_MASK  (1U << APPTASK_MODBUS_TASK_EVENT_ID)
#define APPTASK_FOTA_TASK_EVENT_MASK    (1U << APPTASK_FOTA_TASK_EVENT_ID)
#define APPTASK_MONITOR_TASK_EVENT_MASK (1U << APPTASK_MONITOR_TASK_EVENT_ID)
#define APPTASK_TCPECHO_TASK_EVENT_MASK (1U << APPTASK_TCPECHO_TASK_EVENT_ID)
#define APPTASK_MAIN_TASK_EVENT_MASK    (1U << APPTASK_MAIN_TASK_EVENT_ID)
#define APPTASK_LCDMANAGE_TASK_EVENT_MASK \
    (1U << APPTASK_LCDMANAGE_TASK_EVENT_ID)

#define APPTASK_ALL_TASK_EVENT_MASK                                        \
    (APPTASK_LOGGING_TASK_EVENT_MASK | APPTASK_MODBUS_TASK_EVENT_MASK |    \
     APPTASK_FOTA_TASK_EVENT_MASK | APPTASK_MONITOR_TASK_EVENT_MASK |      \
     APPTASK_TCPECHO_TASK_EVENT_MASK | APPTASK_LCDMANAGE_TASK_EVENT_MASK | \
     APPTASK_MAIN_TASK_EVENT_MASK)

#define APPTASK_BYTE_POOL_SIZE                (10U * 1024U)
#define APPTASK_DEFAULT_THREAD_STACK_SIZE     (1U * 1024U)
#define APPTASK_DEFAULT_THREAD_PRIORITY       (1U)
#define APPTASK_DEFAULT_THREAD_PREEMPT_THRESH (1U)

extern TX_EVENT_FLAGS_GROUP AppTask_TaskInitDoneEvent;
extern UCHAR                AppTask_MemoryPool[APPTASK_BYTE_POOL_SIZE];

/* Task Function Prototypes */
void AppTask_LogThread(void* pvParameters);
void AppTask_ModbusThread(void* pvParameters);
void AppTask_FotaThread(void* pvParameters);
void AppTask_MonitorThread(void* pvParameters);
void AppTask_TcpEchoThread(void* pvParameters);
void AppTask_LcdManThread(void* pvParameters);

#endif /* APP_TASKS_H */
