/*
 * Copyright (c) 2026
 * All rights reserved.
 */

/*
 * Logging backend: formats lines, writes to RTT, and queues syslog messages.
 */

#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "SEGGER_RTT.h"
#include "app_log.h"
#include "app_main.h"
#include "app_tasks.h"
#include "bsp.h"
#include "jerry_device_registers.h"
#include "network_sync.h"
#include "nx_api.h"
#include "rtc_manager.h"
#include "stm32h5xx_hal.h"
#include "tx_api.h"

/* ========================================================================== */
/*                 Private Definitions and Macros                             */
/* ========================================================================== */
#define SYSLOG_STATE_UNCONFIG          (0U)
#define SYSLOG_STATE_INIT              (1U)
#define SYSLOG_PRI(facility, severity) (((facility) * 8U) + (severity))
#define FACILITY_USER                  (1U)
#define SYSLOG_APP_NAME                "jerry"

#if CMAKE_ENABLE_SYSLOG
#define SYSLOG_PORT        (514U)
#define SYSLOG_SLOT_COUNT  (4U) /* 4 x 256 B = 1 KB budget */
#define SYSLOG_SLOT_SIZE   (LOG_MAX_MSG_LEN)
#define SYSLOG_QUEUE_BYTES (SYSLOG_SLOT_COUNT * sizeof(ULONG))
#define SYSLOG_IDLE_TICKS  (TX_MS_TO_TICKS(1000U))
#endif

/* ========================================================================== */
/*                 Private Variables                                          */
/* ========================================================================== */
static int Logging_Level = LOG_LEVEL_WARNING;

#if CMAKE_ENABLE_SYSLOG
static char     s_slot_pool[SYSLOG_SLOT_COUNT][SYSLOG_SLOT_SIZE];
static ULONG    s_free_storage[SYSLOG_SLOT_COUNT];
static ULONG    s_ready_storage[SYSLOG_SLOT_COUNT];
static TX_QUEUE s_free_queue;
static TX_QUEUE s_ready_queue;

/* Set by AppTask_LogThread once both queues exist. Read by Applog_Syslog. */
static volatile bool s_syslog_ready = false;

static NX_UDP_SOCKET s_syslog_socket;
static bool          s_syslog_socket_created = false;
static ULONG         s_dest_ip               = 0UL;
#endif

/* ========================================================================== */
/*                 Private Function Prototypes                                */
/* ========================================================================== */
#if CMAKE_ENABLE_SYSLOG
static UINT Logging_QueuesInit(void);
static UINT Logging_UdpSendInit(void);
static UINT Logging_UdpSendString(char *message);
#endif

/* ========================================================================== */
/*                 Public Functions                                           */
/* ========================================================================== */

void AppLog_SetLevel(int level) { Logging_Level = level; }

int AppLog_GetLevel(void) { return Logging_Level; }

void AppLog_Message(int level, int syslog_severity, const char *level_str,
                    const char *fmt, ...)
{
    if (level < Logging_Level)
    {
        return;
    }

    char        combined_buf[LOG_MAX_MSG_LEN];
    int         offset = 0;
    const char *hostname;

    App_RTC_TimeTypeDef timeDate = {0};

    const char      *tag_task_name  = "-";
    const TX_THREAD *current_thread = tx_thread_identify();
    if ((current_thread != NULL) && (current_thread->tx_thread_name != NULL))
    {
        tag_task_name = current_thread->tx_thread_name;
    }

    hostname = App_GetModbusIdString();

    if (RTC_Manager_GetTimeAndDate(&timeDate) == true)
    {
        uint32_t ms = RTC_Manager_GetTimeWithMs(&timeDate);
        char     timestamp[32];
        (void)snprintf(timestamp, sizeof(timestamp),
                       "20%02d-%02d-%02dT%02d:%02d:%02d.%03luZ", timeDate.year,
                       timeDate.month, timeDate.date, timeDate.hours,
                       timeDate.minutes, timeDate.seconds, (unsigned long)ms);
        offset = snprintf(combined_buf, sizeof(combined_buf),
                          "<%u>1 %s %s %s %s %s - \xEF\xBB\xBF",
                          (unsigned int)SYSLOG_PRI(
                              FACILITY_USER, (unsigned int)syslog_severity),
                          timestamp,  // ISO 8601
                          hostname, SYSLOG_APP_NAME, tag_task_name, level_str);
    }
    else
    {
        uint32_t ticks = (uint32_t)tx_time_get();
        offset = snprintf(combined_buf, sizeof(combined_buf), "[%lu] [%s] ",
                          (unsigned long)ticks, level_str);
    }

    if ((offset < 0) || (offset >= (int)sizeof(combined_buf)))
    {
        return;  // snprintf error or buffer too small
    }

    va_list args;
    va_start(args, fmt);
    int msg_len = vsnprintf(&combined_buf[offset],
                            sizeof(combined_buf) - (size_t)offset - 2U, fmt,
                            args);  // leave room for \r\n
    va_end(args);

    if (msg_len > 0)
    {
        offset += msg_len;
        if (offset >= (int)sizeof(combined_buf) - 2)
        {
            offset = (int)(sizeof(combined_buf) - 3U);
        }

        // Add explicit newline
        combined_buf[offset] = '\r';
        offset++;
        combined_buf[offset] = '\n';
        offset++;
        combined_buf[offset] = '\0';

        (void)SEGGER_RTT_Write(0, combined_buf, (unsigned int)offset);

#if CMAKE_ENABLE_SYSLOG
        // Pass the fully formatted string to the syslog queue
        Applog_Syslog(combined_buf);
#endif
    }
}

void AppLog_Init(void)
{
    SEGGER_RTT_Init();
#ifdef DEBUG
    AppLog_SetLevel(LOG_LEVEL_VERBOSE);
#else
    AppLog_SetLevel(LOG_LEVEL_WARNING);
#endif
}

/* Non-blocking enqueue. Drops the line if not ready or no free slot. */
void Applog_Syslog(const char *msg)
{
#if CMAKE_ENABLE_SYSLOG
    ULONG slot_idx = 0UL;

    /* Handler mode (IPSR != 0): ThreadX queues are not ISR-safe; drop. */
    if (__get_IPSR() != 0U)
    {
        return;
    }

    if ((!s_syslog_ready) || (msg == NULL))
    {
        return;
    }

    /* No free slot: drop the newest line rather than block the caller. */
    if (tx_queue_receive(&s_free_queue, &slot_idx, TX_NO_WAIT) !=
        (UINT)TX_SUCCESS)
    {
        return;
    }

    size_t len = strlen(msg);
    if (len > (SYSLOG_SLOT_SIZE - 1U))
    {
        len = SYSLOG_SLOT_SIZE - 1U;
    }
    (void)memcpy(s_slot_pool[slot_idx], msg, len);
    s_slot_pool[slot_idx][len] = '\0';

    if (tx_queue_send(&s_ready_queue, &slot_idx, TX_NO_WAIT) !=
        (UINT)TX_SUCCESS)
    {
        /* Should not happen (slots are conserved); return slot to pool. */
        (void)tx_queue_send(&s_free_queue, &slot_idx, TX_NO_WAIT);
    }
#else
    (void)msg;
#endif
}

void AppTask_LogThread(ULONG pvParameters)
{
    (void)pvParameters;

#if CMAKE_ENABLE_SYSLOG
    UINT queue_status = Logging_QueuesInit();
    if (queue_status == (UINT)TX_SUCCESS)
    {
        s_syslog_ready = true;
    }
#endif

    /* let wait for all other task configuration to finish */
    ULONG actual_flags = 0UL;

    (void)tx_event_flags_set(&AppTask_TaskInitDoneEvent,
                             APPTASK_LOGGING_TASK_EVENT_MASK, TX_OR);
    (void)tx_event_flags_get(&AppTask_TaskInitDoneEvent,
                             APPTASK_ALL_TASK_EVENT_MASK, TX_AND, &actual_flags,
                             TX_WAIT_FOREVER);

#if CMAKE_ENABLE_SYSLOG
    bool isTcpReady;
    /* Wait for network to be enabled */
    do
    {
        isTcpReady = NetworkSync_WaitForTcpReady();
        (void)HAL_IWDG_Refresh(&hiwdg);
    } while (!isTcpReady);

    (void)Logging_UdpSendInit();

    LOG_INF("Syslog Logging started");

    for (;;)
    {
        ULONG slot_idx = 0UL;

        if (tx_queue_receive(&s_ready_queue, &slot_idx, TX_WAIT_FOREVER) ==
            (UINT)TX_SUCCESS)
        {
            (void)Logging_UdpSendString(s_slot_pool[slot_idx]);
            (void)tx_queue_send(&s_free_queue, &slot_idx, TX_NO_WAIT);
        }
        else
        {
            (void)tx_thread_sleep(SYSLOG_IDLE_TICKS);
        }
    }
#else
    for (;;)
    {
        (void)tx_thread_sleep(TX_MS_TO_TICKS(1000U));
    }
#endif
}

/* ========================================================================== */
/*                 Private Functions                                          */
/* ========================================================================== */

#if CMAKE_ENABLE_SYSLOG
/* Creates the slot queues and fills the free queue. Called once at startup. */
static UINT Logging_QueuesInit(void)
{
    char name1[] = "Syslog Free";
    char name2[] = "Syslog Ready";
    UINT status  = tx_queue_create(&s_free_queue, name1, TX_1_ULONG,
                                   s_free_storage, (ULONG)SYSLOG_QUEUE_BYTES);
    if (status != (UINT)TX_SUCCESS)
    {
        return status;
    }

    status = tx_queue_create(&s_ready_queue, name2, TX_1_ULONG, s_ready_storage,
                             (ULONG)SYSLOG_QUEUE_BYTES);
    if (status != (UINT)TX_SUCCESS)
    {
        return status;
    }

    for (ULONG i = 0UL; i < (ULONG)SYSLOG_SLOT_COUNT; i++)
    {
        ULONG idx = i;
        status    = tx_queue_send(&s_free_queue, &idx, TX_NO_WAIT);
        if (status != (UINT)TX_SUCCESS)
        {
            return status;
        }
    }

    return (UINT)TX_SUCCESS;
}

/* Creates and binds the UDP socket. Destination is read once at init. */
static UINT Logging_UdpSendInit(void)
{
    const jerry_device_holding_registers_t *hrRegs;
    uint32_t                                sntp_ip;
    char                                    name[] = "Syslog UDP Socket";

    UINT status = nx_udp_socket_create(
        &NetX_IpInstance, &s_syslog_socket, name, NX_IP_NORMAL,
        NX_FRAGMENT_OKAY, NX_IP_TIME_TO_LIVE, (ULONG)SYSLOG_SLOT_COUNT);
    if (status != (UINT)NX_SUCCESS)
    {
        return status;
    }
    s_syslog_socket_created = true;

    hrRegs  = jerry_device_get_holding_registers();
    sntp_ip = hrRegs->sntp_server_ip;

    s_dest_ip = IP_ADDRESS((sntp_ip >> 24) & 0xFFU, (sntp_ip >> 16) & 0xFFU,
                           (sntp_ip >> 8) & 0xFFU, sntp_ip & 0xFFU);

    // cppcheck-suppress misra-c2012-7.2
    status = nx_udp_socket_bind(&s_syslog_socket, NX_ANY_PORT,
                                (ULONG)NX_WAIT_FOREVER);
    if (status != (UINT)NX_SUCCESS)
    {
        (void)nx_udp_socket_delete(&s_syslog_socket);
        s_syslog_socket_created = false;
    }

    return status;
}

/* Sends one line as a UDP datagram.
 * Ownership: NetX takes the packet only on NX_SUCCESS (the send macro NULLs
 * the local pointer). On any failure the packet is still ours, so it is
 * released here to avoid draining the 9-packet pool. */
static UINT Logging_UdpSendString(char *message)
{
    NX_PACKET *packet = NULL;
    UINT       status;
    ULONG      len;

    if (!s_syslog_socket_created)
    {
        return NX_NOT_SUCCESSFUL;
    }

    /* Destination 0.0.0.0: syslog server not configured. Skip the send before
     * allocating a packet, and warn once. RTT is used directly so the warning
     * does not re-enter the syslog queue. */
    if (0UL == s_dest_ip)
    {
        static bool s_dest_unset_warned = false;
        if (!s_dest_unset_warned)
        {
            static const char kUnsetMsg[] =
                "[Logging] syslog server IP not set; syslog send skipped\r\n";
            s_dest_unset_warned = true;
            (void)SEGGER_RTT_Write(0, kUnsetMsg, sizeof(kUnsetMsg) - 1U);
        }
        return NX_NOT_SUCCESSFUL;
    }

    len = (ULONG)strlen(message);

    status = nx_packet_allocate(&NetX_PacketPool0, &packet, NX_UDP_PACKET,
                                NX_NO_WAIT);
    if (status != (UINT)NX_SUCCESS)
    {
        return status;
    }

    status = nx_packet_data_append(packet, message, len, &NetX_PacketPool0,
                                   NX_NO_WAIT);
    if (status != (UINT)NX_SUCCESS)
    {
        (void)nx_packet_release(packet);
        return status;
    }

    status =
        nx_udp_socket_send(&s_syslog_socket, packet, s_dest_ip, SYSLOG_PORT);
    if ((UINT)NX_SUCCESS != status)
    {
        static bool s_send_fail_warned = false;
        /* Send failed: NetX did not take the packet, so release it here. */
        (void)nx_packet_release(packet);
        if (!s_send_fail_warned)
        {
            static const char kFailMsg[] =
                "[Logging] syslog UDP send failed; packet released\r\n";
            s_send_fail_warned = true;
            (void)SEGGER_RTT_Write(0, kFailMsg, sizeof(kFailMsg) - 1U);
        }
    }

    return status;
}
#endif

/* ========================================================================== */
/*                 newlib retarget                                            */
/* ========================================================================== */

// cppcheck-suppress [constParameterPointer, misra-c2012-8.4]
int _write(int file, char *ptr, int len)
{
    (void)file;
    static int rtt_initialized = 0;
    if (rtt_initialized == 0)
    {
        SEGGER_RTT_Init();
        rtt_initialized = 1;
    }
    return SEGGER_RTT_Write(0, ptr, len);
}
