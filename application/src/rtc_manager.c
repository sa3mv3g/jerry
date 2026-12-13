/*
 * Copyright (c) 2026
 * All rights reserved.
 */

#include "rtc_manager.h"

#include <stdio.h>

#include "app_log.h"
#include "stm32h5xx_hal.h"

extern RTC_HandleTypeDef hrtc;

static void rtc_manager_unixtime_to_date_time(uint64_t epoch_sec, uint8_t *year,
                                              uint8_t *month, uint8_t *day,
                                              uint8_t *hours, uint8_t *mins,
                                              uint8_t *secs)
{
    uint64_t days = epoch_sec / 86400ULL;
    uint64_t rem  = epoch_sec % 86400ULL;
    *hours        = (uint8_t)(rem / 3600ULL);
    rem           = rem % 3600ULL;
    *mins         = (uint8_t)(rem / 60ULL);
    *secs         = (uint8_t)(rem % 60ULL);

    int64_t  z   = (int64_t)days + 719468LL;
    int64_t  era = (z >= 0 ? z : z - 146096LL) / 146097LL;
    unsigned doe = (unsigned)(z - era * 146097LL);
    unsigned yoe = (doe - doe / 1460U + doe / 36524U - doe / 146096U) / 365U;
    int64_t  y   = (int64_t)yoe + era * 400LL;
    unsigned doy = doe - (365U * yoe + yoe / 4U - yoe / 100U);
    unsigned mp  = (5U * doy + 2U) / 153U;
    unsigned d   = doy - (153U * mp + 2U) / 5U + 1U;
    unsigned m   = mp < 10U ? mp + 3U : mp - 9U;
    y            = y + (m <= 2U ? 1 : 0);

    *year  = (uint8_t)(y >= 2000LL ? (y - 2000LL) : y);
    *month = (uint8_t)m;
    *day   = (uint8_t)d;
}

void BSP_RTC_SetUnixTimestamp(unsigned int sec, unsigned int us)
{
    uint64_t local_sec = (uint64_t)sec + 19800ULL;
    uint8_t  year      = 0U;
    uint8_t  month     = 0U;
    uint8_t  day       = 0U;
    uint8_t  hours     = 0U;
    uint8_t  mins      = 0U;
    uint8_t  secs      = 0U;

    rtc_manager_unixtime_to_date_time(local_sec, &year, &month, &day, &hours,
                                      &mins, &secs);

    RTC_TimeTypeDef sTime = {0};
    sTime.Hours           = hours;
    sTime.Minutes         = mins;
    sTime.Seconds         = secs;
    sTime.TimeFormat      = RTC_HOURFORMAT_24;
    sTime.DayLightSaving  = RTC_DAYLIGHTSAVING_NONE;
    sTime.StoreOperation  = RTC_STOREOPERATION_RESET;

    uint32_t prediv_s    = hrtc.Init.SynchPrediv;
    sTime.SecondFraction = prediv_s;
    sTime.SubSeconds =
        prediv_s -
        (uint32_t)((((uint64_t)prediv_s + 1ULL) * (uint64_t)us) / 1000000ULL);

    RTC_DateTypeDef sDate = {0};
    sDate.Date            = day;
    sDate.Month           = month;
    sDate.Year            = year;
    sDate.WeekDay         = 1U;

    (void)HAL_RTC_SetTime(&hrtc, &sTime, RTC_FORMAT_BIN);
    (void)HAL_RTC_SetDate(&hrtc, &sDate, RTC_FORMAT_BIN);
}

void RTC_Manager_Init(void) {}

bool RTC_Manager_GetTimeAndDate(App_RTC_TimeTypeDef *pTimeDate)
{
    bool            retval = false;
    RTC_TimeTypeDef sTime  = {0};
    RTC_DateTypeDef sDate  = {0};

    if (pTimeDate != NULL)
    {
        if (HAL_RTC_GetTime(&hrtc, &sTime, RTC_FORMAT_BIN) == HAL_OK)
        {
            if (HAL_RTC_GetDate(&hrtc, &sDate, RTC_FORMAT_BIN) == HAL_OK)
            {
                pTimeDate->hours           = sTime.Hours;
                pTimeDate->minutes         = sTime.Minutes;
                pTimeDate->seconds         = sTime.Seconds;
                pTimeDate->date            = sDate.Date;
                pTimeDate->month           = sDate.Month;
                pTimeDate->year            = sDate.Year;
                pTimeDate->weekday         = sDate.WeekDay;
                pTimeDate->subseconds      = sTime.SubSeconds;
                pTimeDate->second_fraction = sTime.SecondFraction;

                retval = true;
            }
        }
    }

    return retval;
}

uint32_t RTC_Manager_GetTimeWithMs(App_RTC_TimeTypeDef *pTimeDate)
{
    return (uint32_t)RTC_Manager_GetTimeAndDate(pTimeDate);
}

bool RTC_Manager_SetTimeAndDate(const App_RTC_TimeTypeDef *pTimeDate)
{
    bool            retval = false;
    RTC_TimeTypeDef sTime  = {0};
    RTC_DateTypeDef sDate  = {0};

    if (pTimeDate != NULL)
    {
        sTime.Hours          = pTimeDate->hours;
        sTime.Minutes        = pTimeDate->minutes;
        sTime.Seconds        = pTimeDate->seconds;
        sTime.TimeFormat     = RTC_HOURFORMAT_24;
        sTime.DayLightSaving = RTC_DAYLIGHTSAVING_NONE;
        sTime.StoreOperation = RTC_STOREOPERATION_RESET;

        sDate.Date    = pTimeDate->date;
        sDate.Month   = pTimeDate->month;
        sDate.Year    = pTimeDate->year;
        sDate.WeekDay = pTimeDate->weekday;

        if (HAL_RTC_SetTime(&hrtc, &sTime, RTC_FORMAT_BIN) == HAL_OK)
        {
            if (HAL_RTC_SetDate(&hrtc, &sDate, RTC_FORMAT_BIN) == HAL_OK)
            {
                retval = true;
            }
        }
    }

    return retval;
}

void RTC_Manager_PrintCurrentTime(void)
{
    App_RTC_TimeTypeDef timeDate;

    if (RTC_Manager_GetTimeAndDate(&timeDate))
    {
        LOG_INF("Current Time: %02d:%02d:%02d Date: %02d/%02d/%04d",
                (int)timeDate.hours, (int)timeDate.minutes,
                (int)timeDate.seconds, (int)timeDate.date, (int)timeDate.month,
                2000 + (int)timeDate.year);
    }
    else
    {
        LOG_ERR("Error reading RTC");
    }
}
