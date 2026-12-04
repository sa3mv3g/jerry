
/* Counter for sub-interval updates (ADC/AO every 3 s = 6 × 500 ms)
 */
uint32_t update_counter = 0U;

for (;;)
{
    /* Main loop: 500 ms interval */
    tx_thread_sleep(TX_MS_TO_TICKS(500));

    /* Digital inputs: every loop (500 ms) */
    for (uint8_t digitalInputChannelIndex = BSP_GPIODI_INDEX_0;
         digitalInputChannelIndex <= BSP_GPIODI_INDEX_7;
         digitalInputChannelIndex++)
    {
        uint32_t digitalInputValue;
        bool     digitalInputStatus;

        if (BSP_GPIODI_Read(digitalInputChannelIndex, &digitalInputValue) ==
            BSP_OK)
        {
            if (digitalInputValue == GPIO_PIN_SET)
            {
                digitalInputStatus = true;
            }
            else
            {
                digitalInputStatus = false;
            }
            LcdManager_UpdateDigitalInputStatus(digitalInputChannelIndex,
                                                digitalInputStatus);
        }
    }

    /* RTC time: every loop (500 ms) */
    App_RTC_TimeTypeDef timeDate;
    if (RTC_Manager_GetTimeAndDate(&timeDate))
    {
        LcdManager_UpdateTime(timeDate.hours, timeDate.minutes,
                              timeDate.seconds);
    }

    /* Analog inputs (ADC) and outputs (AO): every 3 s (6 × 500 ms)
     */
    update_counter++;
    if (update_counter >= 6U)
    {
        uint16_t pwm_0_amplitude;
        uint16_t pwm_1_amplitude;

        update_counter = 0U;

        /* Update analog inputs (ADC) on LCD */
        if (BSP_ADC1_IsFilterSettled() != 0)
        {
            float32_t raw_volts;
            if (BSP_OK ==
                BSP_ADC1_GetFilteredValue(BSP_ADC1_CHANNEL_A0, &raw_volts))
            {
                LcdManager_UpdateAnalogInput(BSP_ADC1_CHANNEL_A0, raw_volts);
            }

            if (BSP_OK ==
                BSP_ADC1_GetFilteredValue(BSP_ADC1_CHANNEL_A1, &raw_volts))
            {
                LcdManager_UpdateAnalogInput(BSP_ADC1_CHANNEL_A1, raw_volts);
            }
            if (BSP_OK ==
                BSP_ADC1_GetFilteredValue(BSP_ADC1_CHANNEL_A2, &raw_volts))
            {
                LcdManager_UpdateAnalogInput(BSP_ADC1_CHANNEL_A2, raw_volts);
            }
            if (BSP_OK ==
                BSP_ADC1_GetFilteredValue(BSP_ADC1_CHANNEL_A3, &raw_volts))
            {
                LcdManager_UpdateAnalogInput(BSP_ADC1_CHANNEL_A3, raw_volts);
            }
        }

        /* Update analog outputs (PWM duty cycles) on LCD */
        jerry_device_holding_registers_t* regs =
            jerry_device_get_holding_registers();
        RegisterLock_Acquire();
        pwm_0_amplitude = (uint16_t)regs->pwm_0_amplitude;
        pwm_1_amplitude = (uint16_t)regs->pwm_1_amplitude;
        RegisterLock_Release();

        LcdManager_UpdateAnalogOutput(0, pwm_0_amplitude);
        LcdManager_UpdateAnalogOutput(1, pwm_1_amplitude);
    }
}