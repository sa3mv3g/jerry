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

    xEventGroupSync(AppTask_TaskInitDoneEvent, APPTASK_FOTA_TASK_EVENT_MASK,
                    APPTASK_ALL_TASK_EVENT_MASK, portMAX_DELAY);

    for (;;)
    {
        /* Check for updates */
        /* Verify signature */
        /* Write to dual bank */
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}
