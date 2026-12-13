#include "lcd_manager.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "app_log.h"
#include "app_tasks.h"
#include "app_version.h"
#include "bsp.h"
#include "bsp_i2c.h"
#include "digital_output.h"
#include "lcd_i2c.h"
#include "tx_api.h"
#include "tx_semaphore.h"

#define LCD_AI_FIELD_WIDTH                    9U
#define LCD_AI_BUFFER_SIZE                    (LCD_AI_FIELD_WIDTH + 1)
#define LCD_AI_FMT_STR                        "%-*.*s"
#define LCD_MANAGER_COLS_MAX                  (20U)
#define LCD_MANAGER_ROWS_MAX                  (4U)
#define LCD_MANAGER_ADDRESS_7BIT              (0x27U)
#define LCD_MANAGER_ADDRESS_8BIT              (LCD_MANAGER_ADDRESS_7BIT << 1U)
#define LCD_MANAGER_IPV4_ADDR_ROW_ID          (0U)
#define LCD_MANAGER_MODBUS_DEVICE_ADDR_ROW_ID (1U)
#define LCD_MANAGER_DIGITAL_OUTPUT_ROW_ID     (2U)
#define LCD_MANAGER_DIGITAL_INPUT_ROW_ID      (1U)

static char LcdManager_Strings[LCD_MANAGER_ROWS_MAX][LCD_MANAGER_COLS_MAX + 1U];
static TX_SEMAPHORE  LcdManager_UpdateSem;
static uint8_t       LcdManager_IpLastOctet     = 0U;
static uint8_t       LcdManager_ModbusAddress   = 0U;
static uint8_t       LcdManager_DigitalInput    = 0U;
static uint8_t       LcdManager_RtcHours        = 0U;
static uint8_t       LcdManager_RtcMinutes      = 0U;
static uint8_t       LcdManager_RtcSeconds      = 0U;
static uint16_t      LcdManager_DigitalOutput   = 0U;
static uint16_t      LcdManager_AnalogOutput[4] = {0};
static float         LcdManager_AnalogInput[4]  = {0.0f, 0.0f, 0.0f, 0.0f};
static volatile bool LcdManager_RowDirty[LCD_MANAGER_ROWS_MAX] = {false, false,
                                                                  false, false};
static LcdI2cHandle  lcd_handle;

/**
 * @brief Mark an LCD row as needing a redraw and wake the LCD task.
 * @param row Row index (0 .. LCD_MANAGER_ROWS_MAX-1).
 */
static void lcdManager_MarkRowDirty(uint8_t row)
{
    if (row < LCD_MANAGER_ROWS_MAX)
    {
        UINT saved               = tx_interrupt_control(TX_INT_DISABLE);
        LcdManager_RowDirty[row] = true;
        (void)tx_interrupt_control(saved);

        if (LcdManager_UpdateSem.tx_semaphore_id == TX_SEMAPHORE_ID)
        {
            (void)tx_semaphore_ceiling_put(&LcdManager_UpdateSem, 1U);
        }
    }
}

/**
 * @brief Atomically test-and-clear a row's dirty flag.
 * @param row Row index.
 * @return true if the row was dirty (and has now been cleared).
 */
static bool lcdManager_ClearRowDirty(uint8_t row)
{
    bool was_dirty = false;
    UINT saved     = tx_interrupt_control(TX_INT_DISABLE);
    if (LcdManager_RowDirty[row])
    {
        LcdManager_RowDirty[row] = false;
        was_dirty                = true;
    }
    (void)tx_interrupt_control(saved);
    return was_dirty;
}

/* Forward declaration */
static int32_t lcdManager_Send(uint8_t i2c_address, const uint8_t* data,
                               uint16_t length, uint32_t timeout_ms);

static void update_row_0(void)
{
    char temp[32];
    if ((LcdManager_RtcHours >= 24U) || (LcdManager_RtcMinutes >= 60U) ||
        (LcdManager_RtcSeconds >= 60U))
    {
        (void)snprintf(temp, sizeof(temp), "IP:%02X MB:%02X --:--:--",
                       LcdManager_IpLastOctet, LcdManager_ModbusAddress);
    }
    else
    {
        (void)snprintf(temp, sizeof(temp), "IP:%02X MB:%02X %02u:%02u:%02u",
                       LcdManager_IpLastOctet, LcdManager_ModbusAddress,
                       (unsigned)LcdManager_RtcHours,
                       (unsigned)LcdManager_RtcMinutes,
                       (unsigned)LcdManager_RtcSeconds);
    }
    (void)strncpy(LcdManager_Strings[0], temp, (size_t)LCD_MANAGER_COLS_MAX);
    LcdManager_Strings[0][LCD_MANAGER_COLS_MAX] = '\0';
    lcdManager_MarkRowDirty(0U);
}

static void update_row_1(void)
{
    char temp[32];
    (void)snprintf(temp, sizeof(temp), "%02X %04X %05u %05u ",
                   LcdManager_DigitalInput, LcdManager_DigitalOutput,
                   (unsigned int)(LcdManager_AnalogOutput[0] % 100000U),
                   (unsigned int)(LcdManager_AnalogOutput[1] % 100000U));
    (void)snprintf(LcdManager_Strings[1], (size_t)LCD_MANAGER_COLS_MAX + 1U,
                   "%.*s", (int)LCD_MANAGER_COLS_MAX, temp);
    lcdManager_MarkRowDirty(1U);
}

static void format_ai(char* buf, float val)
{
    float clamped_val = val;
    if (isnan(clamped_val) != 0)
    {
        (void)snprintf(buf, LCD_AI_BUFFER_SIZE, LCD_AI_FMT_STR,
                       LCD_AI_FIELD_WIDTH, LCD_AI_FIELD_WIDTH, "NaN");
        return;
    }
    if (isinf(clamped_val) != 0)
    {
        (void)snprintf(buf, LCD_AI_BUFFER_SIZE, LCD_AI_FMT_STR,
                       LCD_AI_FIELD_WIDTH, LCD_AI_FIELD_WIDTH,
                       (clamped_val > 0.0f) ? "+Inf" : "-Inf");
        return;
    }

    /* Clamp to a range that can be displayed in LCD_AI_FIELD_WIDTH chars with
     * sign and . */
    if (clamped_val > 99999.999f)
    {
        clamped_val = 99999.999f;
    }
    else if (clamped_val < -9999.999f)
    {
        clamped_val = -9999.999f;
    }
    else
    {
        /* within range */
    }

    char temp[16];
    int  len;

    if ((clamped_val >= 10000.0f) || (clamped_val <= -1000.0f))
    {
        len = snprintf(temp, sizeof(temp), "%.0f", (double)clamped_val);
    }
    else if ((clamped_val >= 1000.0f) || (clamped_val <= -1000.0f))
    {
        len = snprintf(temp, sizeof(temp), "%.1f", (double)clamped_val);
    }
    else if ((clamped_val >= 100.0f) || (clamped_val <= -10.0f))
    {
        len = snprintf(temp, sizeof(temp), "%.2f", (double)clamped_val);
    }
    else
    {
        len = snprintf(temp, sizeof(temp), "%.3f", (double)clamped_val);
    }

    /* Final check to prevent overflow, though clamping should prevent this. */
    if ((size_t)len >= (size_t)LCD_AI_BUFFER_SIZE)
    {
        (void)snprintf(buf, LCD_AI_BUFFER_SIZE, LCD_AI_FMT_STR,
                       LCD_AI_FIELD_WIDTH, LCD_AI_FIELD_WIDTH, "OVF");
    }
    else
    {
        (void)snprintf(buf, LCD_AI_BUFFER_SIZE, LCD_AI_FMT_STR,
                       LCD_AI_FIELD_WIDTH, LCD_AI_FIELD_WIDTH, temp);
    }
}

static void update_row_2(void)
{
    char ai0[10];
    char ai1[10];
    format_ai(ai0, LcdManager_AnalogInput[0]);
    format_ai(ai1, LcdManager_AnalogInput[1]);
    (void)snprintf(LcdManager_Strings[2], (size_t)LCD_MANAGER_COLS_MAX + 1U,
                   "%s %s ", ai0, ai1);
    lcdManager_MarkRowDirty(2U);
}

static void update_row_3(void)
{
    char ai2[10];
    char ai3[10];
    format_ai(ai2, LcdManager_AnalogInput[2]);
    format_ai(ai3, LcdManager_AnalogInput[3]);
    (void)snprintf(LcdManager_Strings[3], (size_t)LCD_MANAGER_COLS_MAX + 1U,
                   "%s %s ", ai2, ai3);
    lcdManager_MarkRowDirty(3U);
}

void AppTask_LcdManThread(ULONG pvParameters)
{
    (void)pvParameters;
    LcdI2cError err;
    char        name[] = "LCD Update";

    (void)tx_semaphore_create(&LcdManager_UpdateSem, name, 0U);
    (void)memset(LcdManager_Strings, (int)' ', sizeof(LcdManager_Strings));
    for (uint8_t lcdRow = 0U; lcdRow < LCD_MANAGER_ROWS_MAX; lcdRow++)
    {
        LcdManager_Strings[lcdRow][LCD_MANAGER_COLS_MAX] = 0;
    }

    update_row_0();
    update_row_1();
    update_row_2();
    update_row_3();

    /* Configure LCD */
    LcdI2cConfig config = {.i2c_address       = LCD_MANAGER_ADDRESS_8BIT,
                           .display_size      = kLcdSize20x4,
                           .i2c_transmit      = lcdManager_Send,
                           .delay_us          = BSP_Delay_Us,
                           .backlight_enabled = true};

    /* Initialize LCD with app-managed handle */
    err = LcdI2c_Init(&lcd_handle, &config);

    if (err == kLcdI2cOk)
    {
        /* LCD initialized successfully — show version splash for 2 seconds */
        (void)LcdI2c_Clear(&lcd_handle);
        (void)LcdI2c_WriteStringAt(&lcd_handle, 0, 3, "www.aics.co.in");
        LcdManager_ShowVersionSplash(APP_VERSION_MAJOR, APP_VERSION_MINOR,
                                     APP_VERSION_PATCH, APP_BUILD_NUMBER,
                                     APP_GIT_HASH, 2000U);
    }

    (void)HAL_IWDG_Refresh(&hiwdg);

    ULONG actual_flags = 0UL;

    (void)tx_event_flags_set(&AppTask_TaskInitDoneEvent,
                             APPTASK_LCDMANAGE_TASK_EVENT_MASK, TX_OR);
    (void)tx_event_flags_get(&AppTask_TaskInitDoneEvent,
                             APPTASK_ALL_TASK_EVENT_MASK, TX_AND, &actual_flags,
                             TX_WAIT_FOREVER);

    /* Thread context (valid wait). The I2C4 mutex used by DigitalOutput_Init()
     * is only usable here, not from tx_application_define(). */
    bsp_error_t doErr = DigitalOutput_Init();
    if (doErr != BSP_OK)
    {
        LOG_ERR("[LCDMan] DigitalOutput_Init failed (err %d)", (int)doErr);
    }

    /* Thread context (valid wait). LcdManager_UpdateSem now exists, so the
     * digital-output LCD state can be synced safely. */
    DigitalOutput_SyncLcd();

    /* Main task loop */
    for (;;)
    {
        /* Block until at least one row has been marked dirty. */
        if ((tx_semaphore_get(&LcdManager_UpdateSem, TX_WAIT_FOREVER) ==
             (UINT)TX_SUCCESS) &&
            (err == kLcdI2cOk))
        {
            bool any_dirty;

            /* Render dirty rows, re-scanning until a full pass finds none.
             * A row marked dirty while we are writing is therefore not lost
             * (BUG-09). */
            do
            {
                any_dirty = false;
                for (uint8_t lcdRow = 0U; lcdRow < LCD_MANAGER_ROWS_MAX;
                     lcdRow++)
                {
                    if (lcdManager_ClearRowDirty(lcdRow))
                    {
                        any_dirty = true;
                        err       = LcdI2c_WriteStringAt(&lcd_handle, 0, lcdRow,
                                                         LcdManager_Strings[lcdRow]);
                    }
                }
            } while (any_dirty && (err == kLcdI2cOk));
        }
    }
}

// cppcheck-suppress misra-c2012-11.8
int32_t lcdManager_Send(uint8_t i2c_address, const uint8_t* data,
                        uint16_t length, uint32_t timeout_ms)
{
    return BSP_I2C_LcdWrite(i2c_address, (uint8_t*)data, length, timeout_ms);
}

void LcdManager_IsLcdReady(TX_SEMAPHORE* isLcdReadySem)
{
    if ((isLcdReadySem != NULL) &&
        (LcdManager_UpdateSem.tx_semaphore_id == TX_SEMAPHORE_ID))
    {
        (void)tx_semaphore_ceiling_put(isLcdReadySem, 1U);
    }
}

/**
 * @brief Parses a string into an 8-bit unsigned integer.
 * @param s The string to parse.
 * @param value Pointer to store the parsed value.
 * @return true if parsing was successful, false otherwise.
 */
static bool parse_uint8(const char* s, uint8_t* value)
{
    const char* ptr = s;
    if ((ptr == NULL) || (*ptr == '\0'))
    {
        return false;
    }
    uint16_t result = 0U;
    while (*ptr != '\0')
    {
        if ((*ptr < '0') || (*ptr > '9'))
        {
            return false; /* Not a digit */
        }
        result =
            (uint16_t)(result * 10U) + (uint16_t)((uint8_t)*ptr - (uint8_t)'0');
        if (result > 255U)
        {
            return false; /* Overflow */
        }
        ptr++;
    }
    *value = (uint8_t)result;
    return true;
}

void LcdManager_UpdateIpv4Address(const char* ipv4)
{
    if (ipv4 != NULL)
    {
        const char* octet_str = ipv4;
        const char* last_dot  = strrchr(ipv4, '.');
        if (last_dot != NULL)
        {
            octet_str = &last_dot[1];
        }

        if (!parse_uint8(octet_str, &LcdManager_IpLastOctet))
        {
            LcdManager_IpLastOctet = 0U; /* Default on parse error */
        }
        update_row_0();
    }
}

void LcdManager_UpdateModbusDeviceAddress(uint8_t address)
{
    LcdManager_ModbusAddress = address;
    update_row_0();
}

void LcdManager_UpdateDigitalOutputStatus(uint8_t channel, bool value)
{
    if (channel < 16U)
    {
        if (value)
        {
            LcdManager_DigitalOutput |= ((uint16_t)1U << (uint16_t)channel);
        }
        else
        {
            LcdManager_DigitalOutput &= ~((uint16_t)1U << (uint16_t)channel);
        }
        update_row_1();
    }
}

void LcdManager_UpdateDigitalInputStatus(uint8_t channel, bool value)
{
    if (channel < 8U)
    {
        if (value)
        {
            LcdManager_DigitalInput |= ((uint16_t)1U << (uint16_t)channel);
        }
        else
        {
            LcdManager_DigitalInput &= ~((uint16_t)1U << (uint16_t)channel);
        }
        update_row_1();
    }
}

void LcdManager_UpdateTime(uint8_t hours, uint8_t minutes, uint8_t seconds)
{
    LcdManager_RtcHours   = hours;
    LcdManager_RtcMinutes = minutes;
    LcdManager_RtcSeconds = seconds;
    update_row_0();
}

void LcdManager_UpdateAnalogInput(uint8_t channel, float value)
{
    if (channel < 4U)
    {
        LcdManager_AnalogInput[channel] = value;
        if (channel < 2U)
        {
            update_row_2();
        }
        else
        {
            update_row_3();
        }
    }
}

void LcdManager_UpdateAnalogOutput(uint8_t channel, uint16_t value)
{
    if (channel < 4U)
    {
        LcdManager_AnalogOutput[channel] = value;
        update_row_1();
    }
}

void LcdManager_ShowVersionSplash(uint16_t version_major,
                                  uint16_t version_minor,
                                  uint16_t version_patch, uint32_t build_number,
                                  const char* git_hash, uint32_t display_ms)
{
    char line[LCD_MANAGER_COLS_MAX + 1U];

    /* Row 0: "v<major>.<minor>.<patch>" */
    (void)snprintf(line, sizeof(line), "v%u.%u.%u", (unsigned)version_major,
                   (unsigned)version_minor, (unsigned)version_patch);
    (void)LcdI2c_WriteStringAt(&lcd_handle, 0, 0, line);

    /* Row 1: build number (Unix timestamp, up to 10 digits) */
    (void)snprintf(line, sizeof(line), "%lu", (unsigned long)build_number);
    (void)LcdI2c_WriteStringAt(&lcd_handle, 0, 1, line);

    /* Row 2: git commit hash (e.g. "9e1c7e83" or "9e1c7e83+" for dirty builds)
     */
    if (git_hash != NULL)
    {
        (void)LcdI2c_WriteStringAt(&lcd_handle, 0, 2, git_hash);
    }

    /* Hold the splash screen for the requested duration */
    tx_thread_sleep(TX_MS_TO_TICKS(display_ms));

    /* Clear the display so normal operation can begin */
    (void)LcdI2c_Clear(&lcd_handle);
}
