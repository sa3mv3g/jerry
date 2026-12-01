/*
 * Copyright (c) 2026
 * All rights reserved.
 */

#include "app_tasks.h"
#include "task.h"
#include "tx_api.h"

/* FOTA Task */
void vFotaTask(void* pvParameters)
{
    (void)pvParameters;

    /* Initialize FOTA (Flash, Security, etc.) */

    ULONG actual_flags = 0UL;

    (void)tx_event_flags_set(&AppTask_TaskInitDoneEvent,
                             APPTASK_FOTA_TASK_EVENT_MASK, TX_OR);
    (void)tx_event_flags_get(&AppTask_TaskInitDoneEvent,
                             APPTASK_ALL_TASK_EVENT_MASK, TX_AND, &actual_flags,
                             TX_WAIT_FOREVER);

    for (;;)
    {
        /* Check for updates */
        /* Verify signature */
        /* Write to dual bank */
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}
