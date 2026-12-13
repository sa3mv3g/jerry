/*
 * Copyright (c) 2026
 * All rights reserved.
 */

#include <stdbool.h>
#include <stdio.h>

#include "app_log.h"
#include "app_tasks.h"
#include "bsp.h"
#include "jerry_device_registers.h"
#include "lcd_manager.h"
#include "register_lock.h"
#include "rtc_manager.h"
#include "tx_api.h"

/* Configuration */
#define MONITOR_INTERVAL_MS       5000U /* Diagnostics every 5 seconds */
#define FULL_STATS_INTERVAL_COUNT 12U   /* Print full stats every 60 seconds */
#define LCD_UPDATE_PERIOD_MS      500U  /* Loop tick and LCD input period */
#define LCD_ANALOG_UPDATE_TICKS   6U    /* ADC and PWM update every 3 seconds */
#define MONITOR_DIAG_TICKS        (MONITOR_INTERVAL_MS / LCD_UPDATE_PERIOD_MS)

/* Tick counter for the 3 second ADC and PWM LCD update */
static uint32_t s_lcd_update_counter = 0U;

/**
 * @brief Print filtered ADC values for all channels
 */
static void print_adc_values(void)
{
    float32_t adc_values[BSP_ADC1_NUM_CHANNELS];

    /* Check if filter has settled */
    if (!BSP_ADC1_IsFilterSettled())
    {
        LOG_INF("[ADC] Filter settling... (%u/%u samples)",
                (unsigned int)BSP_ADC1_GetFilterSampleCount(),
                (unsigned int)BSP_ADC1_FILTER_SETTLING_SAMPLES);
        return;
    }

    /* Get all filtered ADC values */
    if (BSP_ADC1_GetFilteredValuesAll(adc_values) == BSP_OK)
    {
        static char adc_log[128];
        int         offset = 0;

        offset += snprintf(&adc_log[offset], sizeof(adc_log) - (size_t)offset,
                           "[ADC] ");
        for (uint8_t ch = 0U; ch < BSP_ADC1_NUM_CHANNELS; ch++)
        {
            uint32_t mv = (uint32_t)(adc_values[ch]);
            offset +=
                snprintf(&adc_log[offset], sizeof(adc_log) - (size_t)offset,
                         "CH%u:%4u ", (unsigned int)ch, (unsigned int)mv);
        }
        LOG_INF("%s", adc_log);
    }
    else
    {
        LOG_ERR("[ADC] Error reading filtered values");
    }
}

/**
 * @brief Print digital input values for all DI channels (DI0-DI7)
 */
static void print_digital_inputs(void)
{
    static char log_buf[128];
    uint32_t    di_values[8];

    /* Read all digital inputs (for logging only; LCD updates are owned by Main
     * task to avoid lost-update races — see N-01). */
    for (uint8_t i = 0U; i < 8U; i++)
    {
        if (BSP_GPIODI_Read(i, &di_values[i]) != BSP_OK)
        {
            di_values[i] = 0xFFU; /* Mark as error */
        }
    }

    int offset = snprintf(log_buf, sizeof(log_buf), "[DI] ");
    for (uint8_t i = 0U; i < 8U; i++)
    {
        if (offset < (int)sizeof(log_buf))
        {
            if (di_values[i] == 0xFFU)
            {
                offset +=
                    snprintf(&log_buf[offset], sizeof(log_buf) - (size_t)offset,
                             "DI%u=ERR ", (unsigned int)i);
            }
            else
            {
                offset += snprintf(&log_buf[offset],
                                   sizeof(log_buf) - (size_t)offset, "DI%u=%u ",
                                   (unsigned int)i, (unsigned int)di_values[i]);
            }
        }
    }
    LOG_INF("%s", log_buf);
}

/**
 * @brief Update Time and Analog Outputs on LCD
 */
static void update_time_and_ao(void)
{
    /* Logging only; LCD updates are owned by Main task to avoid lost-update
     * races — see N-01. */
    App_RTC_TimeTypeDef timeDate;
    if (RTC_Manager_GetTimeAndDate(&timeDate))
    {
        LOG_INF("[RTC] %02u:%02u:%02u", (unsigned int)timeDate.hours,
                (unsigned int)timeDate.minutes, (unsigned int)timeDate.seconds);
    }

    const jerry_device_holding_registers_t *regs =
        jerry_device_get_holding_registers();

    /* Snapshot the shared register fields under the lock (BUG-04). */
    RegisterLock_Acquire();
    uint16_t pwm_0_duty = (uint16_t)regs->pwm_0_amplitude;
    uint16_t pwm_1_duty = (uint16_t)regs->pwm_1_amplitude;
    RegisterLock_Release();

    LOG_INF("[AO] PWM0:%u PWM1:%u", (unsigned int)pwm_0_duty,
            (unsigned int)pwm_1_duty);
}

/* Update digital inputs and RTC time on LCD. */
static void update_lcd_inputs(void)
{
    for (uint8_t channel = BSP_GPIODI_INDEX_0; channel <= BSP_GPIODI_INDEX_7;
         channel++)
    {
        uint32_t digitalInputValue = 0U;

        if (BSP_GPIODI_Read(channel, &digitalInputValue) == BSP_OK)
        {
            LcdManager_UpdateDigitalInputStatus(
                channel, (digitalInputValue == (uint32_t)GPIO_PIN_SET));
        }
    }

    App_RTC_TimeTypeDef timeDate;
    if (RTC_Manager_GetTimeAndDate(&timeDate))
    {
        LcdManager_UpdateTime(timeDate.hours, timeDate.minutes,
                              timeDate.seconds);
    }
}

/* Update ADC inputs and PWM outputs on LCD every 3 seconds. */
static void update_lcd_analog(void)
{
    s_lcd_update_counter++;
    if (s_lcd_update_counter < LCD_ANALOG_UPDATE_TICKS)
    {
        return;
    }
    s_lcd_update_counter = 0U;

    if (BSP_ADC1_IsFilterSettled())
    {
        for (uint8_t channel = BSP_ADC1_CHANNEL_A0;
             channel <= BSP_ADC1_CHANNEL_A3; channel++)
        {
            float32_t raw_volts = 0.0F;

            if (BSP_ADC1_GetFilteredValue(channel, &raw_volts) == BSP_OK)
            {
                LcdManager_UpdateAnalogInput(channel, raw_volts);
            }
        }
    }

    const jerry_device_holding_registers_t *regs =
        jerry_device_get_holding_registers();

    RegisterLock_Acquire();
    uint16_t pwm_0_amplitude = (uint16_t)regs->pwm_0_amplitude;
    uint16_t pwm_1_amplitude = (uint16_t)regs->pwm_1_amplitude;
    RegisterLock_Release();

    LcdManager_UpdateAnalogOutput(0U, pwm_0_amplitude);
    LcdManager_UpdateAnalogOutput(1U, pwm_1_amplitude);
}

/* Stack Monitor Thread */
void AppTask_MonitorThread(ULONG pvParameters)
{
    (void)pvParameters;

    uint32_t stats_counter   = 0U;
    uint32_t diag_tick_count = 0U;

    (void)HAL_IWDG_Refresh(&hiwdg);

    ULONG actual_flags = 0UL;

    (void)tx_event_flags_set(&AppTask_TaskInitDoneEvent,
                             APPTASK_MONITOR_TASK_EVENT_MASK, TX_OR);
    (void)tx_event_flags_get(&AppTask_TaskInitDoneEvent,
                             APPTASK_ALL_TASK_EVENT_MASK, TX_AND, &actual_flags,
                             TX_WAIT_FOREVER);

    LOG_INF("[Monitor] Task started - monitoring diagnostics");

    for (;;)
    {
        (void)HAL_IWDG_Refresh(&hiwdg);

        update_lcd_inputs();
        update_lcd_analog();

        diag_tick_count++;
        if (diag_tick_count >= MONITOR_DIAG_TICKS)
        {
            diag_tick_count = 0U;

            print_digital_inputs();
            print_adc_values();
            update_time_and_ao();

            stats_counter++;
            if (stats_counter >= FULL_STATS_INTERVAL_COUNT)
            {
                stats_counter = 0U;
            }
        }

        (void)tx_thread_sleep(TX_MS_TO_TICKS(LCD_UPDATE_PERIOD_MS));
    }
}
