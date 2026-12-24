/*
 * Copyright (c) 2026
 * All rights reserved.
 *
 * Modbus TCP Server Task
 *
 * This task implements a Modbus TCP server that listens on port 502
 * and handles Modbus requests using the generated register callbacks.
 *
 * Transport: native NetX Duo TCP API (no BSD shim). One client is served at a
 * time; the listener is re-armed after each connection closes.
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "app_data_pool.h"
#include "app_log.h"
#include "app_main.h"
#include "app_tasks.h"
#include "bsp.h"
#include "data_pool.h"
#include "lcd_manager.h"
#include "modbus.h"
#include "modbus_callbacks.h"
#include "modbus_internal.h"
#include "network_sync.h"
#include "nx_api.h"
#include "stm32h5xx_hal.h"
#include "stm32h5xx_ll_cortex.h"
#include "tx_api.h"

/* ==========================================================================
 * Configuration
 * ========================================================================== */

/** Modbus TCP port number (library default, 502) */
#define MODBUS_TCP_PORT MODBUS_TCP_DEFAULT_PORT

/** Base Modbus slave/unit ID (added to DEVADDR value) */
#define MODBUS_UNIT_ID_BASE 1U

/** Single-client policy: one pending connection in the listen queue */
#define MODBUS_LISTEN_QUEUE_SIZE 1U

/** TCP receive window (2 x 1460 MSS; ADUs are <= 260 B) */
#define MODBUS_TCP_WINDOW_SIZE 2920UL

/** Accept wait; wakes the thread periodically to refresh the watchdog */
#define MODBUS_ACCEPT_TIMEOUT_MS 1000U

#define MODBUS_RECV_POLL_MS 100U

/** Idle time (no received data) after which the connection is closed */
#define MODBUS_RECV_TIMEOUT_MS 3000U

/** Wait used for packet allocation, data append and send */
#define MODBUS_PACKET_WAIT_MS 1000U

/** Wait used for graceful socket disconnect */
#define MODBUS_CLOSE_TIMEOUT_MS 1000U

/** Delay before retrying a failed listener setup */
#define MODBUS_LISTEN_RETRY_MS 5000U

/* ==========================================================================
 * Private Data
 * ========================================================================== */

/** Listening / connection socket (single client, statically allocated) */
static NX_TCP_SOCKET s_modbus_socket;

/** True once nx_tcp_socket_create() has succeeded */
static bool s_modbus_socket_created = false;

/** True while the socket is in the listen state on MODBUS_TCP_PORT */
static bool s_is_listening = false;

/**
 * Socket of the connection currently being served, or NULL. Read from the
 * IWDG early-wakeup callback (App_ModbusThread_AbortAllConnections), hence
 * volatile.
 */
static NX_TCP_SOCKET *volatile s_active_socket = NULL;

/**
 * Set from the IWDG early-wakeup ISR to request an abort of the active
 * connection. The Modbus thread polls this flag and performs the disconnect in
 * thread context, where NetX Duo calls are permitted.
 */
static volatile bool s_abort_requested = false;

/** Receive buffer */
static uint8_t s_rx_buffer[MODBUS_TCP_MAX_ADU_SIZE];

/** Transmit buffer */
static uint8_t s_tx_buffer[MODBUS_TCP_MAX_ADU_SIZE];

/** Modbus unit ID (initialized from DEVADDR pins) */
static uint8_t s_modbus_unit_id = MODBUS_UNIT_ID_BASE;

static char s_modbus_unit_id_string[APP_MODBUSID_STR_MAX_SZ_BYTES];

/** Static Modbus protocol context (no void* cast, MISRA Rule 11.5) */
static modbus_context_t s_modbus_ctx;
static bool             s_modbus_ctx_ready = false;

/* ==========================================================================
 * Private Function Prototypes
 * ========================================================================== */

static void modbus_tcp_server_thread(void *arg);
static void modbus_handle_connection(NX_TCP_SOCKET *socket_ptr);
static UINT modbus_process_rx_buffer(NX_TCP_SOCKET *socket_ptr,
                                     uint16_t      *total_len_ptr);
static UINT modbus_send_response(NX_TCP_SOCKET *socket_ptr, const uint8_t *data,
                                 uint16_t len);
static modbus_error_t modbus_process_request(const uint8_t *request,
                                             uint16_t       request_len,
                                             uint8_t       *response,
                                             uint16_t      *response_len);

/* ==========================================================================
 * Public Functions
 * ========================================================================== */

void AppTask_ModbusThread(ULONG pvParameters)
{
    (void)pvParameters;

    uint8_t         dev_addr;
    uint16_t        initDigitalOutputCoilsValues;
    bool            isTcpReady;
    modbus_config_t modbus_cfg;

    LOG_INF("[Modbus] Task Started");

    /* Read device address from DEVADDR pins and set Modbus unit ID */
    dev_addr         = BSP_GetDeviceAddress();
    s_modbus_unit_id = MODBUS_UNIT_ID_BASE + dev_addr;

    (void)memset(s_modbus_unit_id_string, 0, sizeof(s_modbus_unit_id_string));
    (void)snprintf(s_modbus_unit_id_string, sizeof(s_modbus_unit_id_string),
                   "%u", (unsigned int)s_modbus_unit_id);

    LOG_INF("[Modbus] Device address from DEVADDR pins: %u, Unit ID: %u",
            (unsigned int)dev_addr, (unsigned int)s_modbus_unit_id);

    /* Initialize Modbus protocol context (reuses library scratch buffers) */
    (void)memset(&modbus_cfg, 0, sizeof(modbus_cfg));
    modbus_cfg.mode               = MODBUS_MODE_SLAVE;
    modbus_cfg.protocol           = MODBUS_PROTOCOL_TCP;
    modbus_cfg.unit_id            = s_modbus_unit_id;
    modbus_cfg.transport.tcp.port = MODBUS_TCP_PORT;

    if (modbus_init(&s_modbus_ctx, &modbus_cfg) == MODBUS_OK)
    {
        s_modbus_ctx_ready = true;
    }
    else
    {
        LOG_ERR("[Modbus] modbus_init failed!");
        s_modbus_ctx_ready = false;
    }

    {
        DataPool_CtxType *ctx = AppDataPool_GetCtx();
        float             s0  = 1.0F;
        float             o0  = 0.0F;
        float             d0  = 0.0F;
        float             s1  = 1.0F;
        float             o1  = 0.0F;
        float             d1  = 0.0F;
        float             s2  = 1.0F;
        float             o2  = 0.0F;
        float             d2  = 0.0F;
        float             s3  = 1.0F;
        float             o3  = 0.0F;
        float             d3  = 0.0F;

        (void)DataPool_Get_Adc0ScalingFactor(ctx, &s0);
        (void)DataPool_Get_Adc0OffsetTerm(ctx, &o0);
        (void)DataPool_Get_Adc0DeadZone(ctx, &d0);
        (void)DataPool_Get_Adc1ScalingFactor(ctx, &s1);
        (void)DataPool_Get_Adc1OffsetTerm(ctx, &o1);
        (void)DataPool_Get_Adc1DeadZone(ctx, &d1);
        (void)DataPool_Get_Adc2ScalingFactor(ctx, &s2);
        (void)DataPool_Get_Adc2OffsetTerm(ctx, &o2);
        (void)DataPool_Get_Adc2DeadZone(ctx, &d2);
        (void)DataPool_Get_Adc3ScalingFactor(ctx, &s3);
        (void)DataPool_Get_Adc3OffsetTerm(ctx, &o3);
        (void)DataPool_Get_Adc3DeadZone(ctx, &d3);

        LOG_INF("[Modbus] Calibration values:");
        LOG_INF("[Modbus]   ADC0: scale=%.6f  offset=%.6f  dead_zone=%.6f",
                (double)s0, (double)o0, (double)d0);
        LOG_INF("[Modbus]   ADC1: scale=%.6f  offset=%.6f  dead_zone=%.6f",
                (double)s1, (double)o1, (double)d1);
        LOG_INF("[Modbus]   ADC2: scale=%.6f  offset=%.6f  dead_zone=%.6f",
                (double)s2, (double)o2, (double)d2);
        LOG_INF("[Modbus]   ADC3: scale=%.6f  offset=%.6f  dead_zone=%.6f",
                (double)s3, (double)o3, (double)d3);
    }

    (void)HAL_IWDG_Refresh(&hiwdg);

    ULONG actual_flags = 0UL;

    (void)tx_event_flags_set(&AppTask_TaskInitDoneEvent,
                             APPTASK_MODBUS_TASK_EVENT_MASK, TX_OR);
    (void)tx_event_flags_get(&AppTask_TaskInitDoneEvent,
                             APPTASK_ALL_TASK_EVENT_MASK, TX_AND, &actual_flags,
                             TX_WAIT_FOREVER);

    LcdManager_UpdateModbusDeviceAddress(s_modbus_unit_id);

    initDigitalOutputCoilsValues = 0U;
    if (BSP_OK == BSP_I2CDO_Read(&initDigitalOutputCoilsValues))
    {
        const uint8_t coils[2] = {
            (uint8_t)(initDigitalOutputCoilsValues & 0xFFU),
            (uint8_t)(initDigitalOutputCoilsValues >> 8U)};
        (void)modbus_cb_write_multiple_coils(0U, 16U, coils);
    }

    /* Wait for network to be enabled */
    do
    {
        isTcpReady = NetworkSync_WaitForTcpReady();
        (void)HAL_IWDG_Refresh(&hiwdg);
    } while (!isTcpReady);

    /* Start the Modbus TCP server */
    modbus_tcp_server_thread(NULL);

    /* Should not reach here */
    for (;;)
    {
        (void)tx_thread_sleep(TX_MS_TO_TICKS(1000U));
    }
}

void App_ModbusThread_AbortAllConnections(void)
{
    if (NULL != s_active_socket)
    {
        s_abort_requested = true;
    }
}

uint8_t App_GetModbusId(void) { return s_modbus_unit_id; }
char   *App_GetModbusIdString(void) { return s_modbus_unit_id_string; }

/* ==========================================================================
 * Private Functions
 * ========================================================================== */

static void modbus_tcp_server_thread(void *arg)
{
    UINT status;
    char name[] = "Modbus TCP Socket";

    (void)arg;

    while (!s_modbus_socket_created)
    {
        status = nx_tcp_socket_create(&NetX_IpInstance, &s_modbus_socket, name,
                                      NX_IP_NORMAL, NX_FRAGMENT_OKAY,
                                      NX_IP_TIME_TO_LIVE,
                                      MODBUS_TCP_WINDOW_SIZE, NX_NULL, NX_NULL);
        if ((UINT)NX_SUCCESS == status)
        {
            s_modbus_socket_created = true;
        }
        else
        {
            LOG_ERR(
                "[Modbus] nx_tcp_socket_create failed (%u). Retrying in 5s.",
                (unsigned int)status);
            (void)tx_thread_sleep(TX_MS_TO_TICKS(MODBUS_LISTEN_RETRY_MS));
        }
    }

    for (;;)
    {
        if (!s_is_listening)
        {
            status = nx_tcp_server_socket_listen(
                &NetX_IpInstance, MODBUS_TCP_PORT, &s_modbus_socket,
                MODBUS_LISTEN_QUEUE_SIZE, NX_NULL);
            if ((UINT)NX_SUCCESS != status)
            {
                LOG_ERR(
                    "[Modbus] Failed to listen on port %u (%u). Retrying in "
                    "5s.",
                    (unsigned int)MODBUS_TCP_PORT, (unsigned int)status);
                (void)HAL_IWDG_Refresh(&hiwdg);
                (void)tx_thread_sleep(TX_MS_TO_TICKS(MODBUS_LISTEN_RETRY_MS));
                continue;
            }
            s_is_listening = true;
            LOG_INF("[Modbus] TCP Server listening on port %u",
                    (unsigned int)MODBUS_TCP_PORT);
        }

        status = nx_tcp_server_socket_accept(
            &s_modbus_socket, TX_MS_TO_TICKS(MODBUS_ACCEPT_TIMEOUT_MS));

        if ((UINT)NX_SUCCESS == status)
        {
            LOG_INF("[Modbus] New connection accepted");

            s_abort_requested = false;
            s_active_socket   = &s_modbus_socket;
            modbus_handle_connection(&s_modbus_socket);
            s_active_socket = NULL;

            (void)nx_tcp_socket_disconnect(
                &s_modbus_socket, TX_MS_TO_TICKS(MODBUS_CLOSE_TIMEOUT_MS));
            (void)nx_tcp_server_socket_unaccept(&s_modbus_socket);

            status = nx_tcp_server_socket_relisten(
                &NetX_IpInstance, MODBUS_TCP_PORT, &s_modbus_socket);
            if (((UINT)NX_SUCCESS != status) &&
                ((UINT)NX_CONNECTION_PENDING != status))
            {
                LOG_ERR("[Modbus] Relisten failed (%u). Re-arming listener.",
                        (unsigned int)status);
                (void)nx_tcp_server_socket_unlisten(&NetX_IpInstance,
                                                    MODBUS_TCP_PORT);
                s_is_listening = false;
            }

            LOG_INF("[Modbus] Connection closed");
        }
        else if ((UINT)NX_NOT_LISTEN_STATE == status)
        {
            LOG_ERR("[Modbus] Accept error (%u). Resetting listener.",
                    (unsigned int)status);
            (void)nx_tcp_server_socket_unlisten(&NetX_IpInstance,
                                                MODBUS_TCP_PORT);
            s_is_listening = false;
        }
        else if ((UINT)NX_NOT_CONNECTED == status)
        {
            (void)HAL_IWDG_Refresh(&hiwdg);
        }
        else
        {
            LOG_ERR("[Modbus] Accept failed (%u). Retrying in 5s.",
                    (unsigned int)status);
            (void)HAL_IWDG_Refresh(&hiwdg);
            (void)tx_thread_sleep(TX_MS_TO_TICKS(MODBUS_LISTEN_RETRY_MS));
        }
    }
}

static void modbus_handle_connection(NX_TCP_SOCKET *socket_ptr)
{
    uint16_t total_len = 0U;
    uint32_t idle_time = 0U;

    while (1)
    {
        NX_PACKET *packet_ptr = NULL;
        UINT       status;

        (void)HAL_IWDG_Refresh(&hiwdg);

        if (s_abort_requested)
        {
            LOG_WRN("[Modbus] Abort requested (watchdog early wakeup).");
            (void)nx_tcp_socket_disconnect(socket_ptr, NX_NO_WAIT);
            break;
        }

        status = nx_tcp_socket_receive(socket_ptr, &packet_ptr,
                                       TX_MS_TO_TICKS(MODBUS_RECV_POLL_MS));

        if ((UINT)NX_SUCCESS == status)
        {
            ULONG packet_len = 0UL;
            ULONG copied     = 0UL;

            idle_time = 0U;

            if (NULL == packet_ptr)
            {
                LOG_ERR("[Modbus] Receive returned no packet. Closing.");
                break;
            }

            (void)nx_packet_length_get(packet_ptr, &packet_len);

            if (((ULONG)total_len + packet_len) > (ULONG)sizeof(s_rx_buffer))
            {
                LOG_ERR(
                    "[Modbus] RX buffer overflow. Dropping oversized "
                    "frame.");
                total_len = 0U;
                (void)nx_packet_release(packet_ptr);
                continue;
            }

            status = nx_packet_data_retrieve(packet_ptr,
                                             &s_rx_buffer[total_len], &copied);
            (void)nx_packet_release(packet_ptr);
            if ((UINT)NX_SUCCESS != status)
            {
                LOG_ERR("[Modbus]: Packet retrieve error: %u",
                        (unsigned int)status);
                total_len = 0U;
                continue;
            }

            total_len = (uint16_t)(total_len + (uint16_t)copied);

            status = modbus_process_rx_buffer(socket_ptr, &total_len);
            if ((UINT)NX_SUCCESS != status)
            {
                break;
            }
        }
        else if ((UINT)NX_NOT_CONNECTED == status)
        {
            LOG_INF("[Modbus] Connection closed by peer.");
            break;
        }
        else
        {
            idle_time += MODBUS_RECV_POLL_MS;
            if (idle_time >= MODBUS_RECV_TIMEOUT_MS)
            {
                if (total_len > 0U)
                {
                    LOG_WRN(
                        "[Modbus] Discarding partial frame on timeout (%u "
                        "bytes)",
                        (unsigned int)total_len);
                    total_len = 0U;
                }

                LOG_INF("[Modbus] Idle timeout reached. Closing connection.");
                break;
            }
        }
    }
}

static UINT modbus_process_rx_buffer(NX_TCP_SOCKET *socket_ptr,
                                     uint16_t      *total_len_ptr)
{
    UINT status = (UINT)NX_SUCCESS;

    while (*total_len_ptr >= 6U)
    {
        uint16_t expected_len =
            (uint16_t)((uint16_t)((s_rx_buffer[4] << 8) | s_rx_buffer[5]) + 6U);

        if (expected_len > sizeof(s_rx_buffer))
        {
            LOG_ERR("[Modbus] Expected length %u exceeds max %u. Dropping.",
                    (unsigned int)expected_len,
                    (unsigned int)sizeof(s_rx_buffer));
            *total_len_ptr = 0U;
            break;
        }

        if (*total_len_ptr < expected_len)
        {
            break;
        }

        modbus_error_t modbus_err;
        uint16_t       response_len = 0U;

        modbus_err = modbus_process_request(s_rx_buffer, expected_len,
                                            s_tx_buffer, &response_len);

        if ((MODBUS_OK == modbus_err) && (response_len > 0U))
        {
            status =
                modbus_send_response(socket_ptr, s_tx_buffer, response_len);
            if ((UINT)NX_SUCCESS != status)
            {
                LOG_ERR("[Modbus]: Send error: %u", (unsigned int)status);
                *total_len_ptr = 0U;
                break;
            }
        }
        else if (MODBUS_OK != modbus_err)
        {
            LOG_ERR("[Modbus]: Process error: %d", (int)modbus_err);
        }
        else
        {
            /* no action */
        }

        if (*total_len_ptr > expected_len)
        {
            uint16_t remaining = (uint16_t)(*total_len_ptr - expected_len);
            (void)memmove(s_rx_buffer, &s_rx_buffer[expected_len], remaining);
            *total_len_ptr = remaining;
        }
        else
        {
            *total_len_ptr = 0U;
        }
    }

    return status;
}

static UINT modbus_send_response(NX_TCP_SOCKET *socket_ptr, const uint8_t *data,
                                 uint16_t len)
{
    NX_PACKET *packet_ptr = NULL;
    UINT       status;

    status = nx_packet_allocate(&NetX_PacketPool0, &packet_ptr, NX_TCP_PACKET,
                                TX_MS_TO_TICKS(MODBUS_PACKET_WAIT_MS));
    if ((UINT)NX_SUCCESS != status)
    {
        return status;
    }

    // cppcheck-suppress misra-c2012-11.8
    status = nx_packet_data_append(packet_ptr, (VOID *)data, (ULONG)len,
                                   &NetX_PacketPool0,
                                   TX_MS_TO_TICKS(MODBUS_PACKET_WAIT_MS));
    if ((UINT)NX_SUCCESS != status)
    {
        (void)nx_packet_release(packet_ptr);
        return status;
    }

    status = nx_tcp_socket_send(socket_ptr, packet_ptr,
                                TX_MS_TO_TICKS(MODBUS_PACKET_WAIT_MS));
    if ((UINT)NX_SUCCESS != status)
    {
        if (NULL != packet_ptr)
        {
            (void)nx_packet_release(packet_ptr);
        }
        LOG_ERR("[Modbus] nx_tcp_socket_send failed (%u)",
                (unsigned int)status);
    }

    return status;
}

static modbus_error_t modbus_process_request(const uint8_t *request,
                                             uint16_t       request_len,
                                             uint8_t       *response,
                                             uint16_t      *response_len)
{
    static modbus_adu_t request_adu;
    static modbus_adu_t response_adu;
    modbus_error_t      err = MODBUS_ERROR_NOT_INITIALIZED;

    if (s_modbus_ctx_ready)
    {
        err = modbus_tcp_parse_frame(request, request_len, &request_adu);
        if (err != MODBUS_OK)
        {
            LOG_ERR("[Modbus]: Frame parse error: %d", (int)err);
        }
        else if ((request_adu.unit_id != 0U) &&
                 (request_adu.unit_id != s_modbus_unit_id))
        {
            *response_len = 0U;
            err           = MODBUS_OK;
        }
        else
        {
            (void)memset(&response_adu, 0, sizeof(response_adu));

            err = modbus_slave_process_pdu(&s_modbus_ctx, &request_adu.pdu,
                                           &response_adu.pdu);
            if (err == MODBUS_OK)
            {
                response_adu.transaction_id = request_adu.transaction_id;
                response_adu.protocol_id    = 0U;
                response_adu.unit_id        = s_modbus_unit_id;

                err = modbus_tcp_build_frame(&response_adu, response,
                                             MODBUS_TCP_MAX_ADU_SIZE,
                                             response_len);
            }
        }
    }

    return err;
}
