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

#include "app_log.h"
#include "app_main.h"
#include "app_tasks.h"
#include "bsp.h"
#include "jerry_device_registers.h"
#include "lcd_manager.h"
#include "modbus_callbacks.h"
#include "modbus_internal.h"
#include "network_sync.h"
#include "nx_api.h"
#include "register_lock.h"
#include "stm32h5xx_hal.h"
#include "stm32h5xx_ll_cortex.h"
#include "tx_api.h"

/* NetX objects created in main.c (tx_application_define). */
extern NX_IP          NetX_IpInstance;
extern NX_PACKET_POOL NetX_PacketPool0;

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

/**
 * Per-call receive wait. Wakes the thread to refresh the watchdog and to check
 * s_abort_requested. Must stay well below the IWDG early-wakeup window (~400 ms,
 * see MX_IWDG_Init) so the abort is acted on before the reset.
 */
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
static bool s_socket_created = false;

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
static uint32_t       modbus_write_eeprom(uint16_t             address,
                                          const uint8_t *const value, size_t len);
static uint32_t       modbus_read_eeprom(uint16_t address, uint8_t *const value,
                                         size_t len);

/* ==========================================================================
 * Public Functions
 * ========================================================================== */

void AppTask_ModbusThread(ULONG pvParameters)
{
    (void)pvParameters;

    uint8_t                           dev_addr;
    uint16_t                          initDigitalOutputCoilsValues;
    jerry_device_holding_registers_t *hrRegs;
    bool                              isTcpReady;
    bsp_error_t                       err;

    LOG_INF("[Modbus] Task Started");

    /* Read device address from DEVADDR pins and set Modbus unit ID */
    err              = BSP_ERROR;
    dev_addr         = BSP_GetDeviceAddress();
    s_modbus_unit_id = MODBUS_UNIT_ID_BASE + dev_addr;

    memset(s_modbus_unit_id_string, 0, sizeof(s_modbus_unit_id_string));
    snprintf(s_modbus_unit_id_string, sizeof(s_modbus_unit_id_string), "%u",
             s_modbus_unit_id);

    LOG_INF("[Modbus] Device address from DEVADDR pins: %u, Unit ID: %u",
            dev_addr, s_modbus_unit_id);

    /* Initialize register data structures and the mutex guarding them */
    jerry_device_registers_init();
    RegisterLock_Init();
    /* Read parameters from EEPROM */
    hrRegs = jerry_device_get_holding_registers();
    do
    {
#define BSP_EEPROM_READ(A, B, C) \
    if (APP_API_STATUS_OK != modbus_read_eeprom(A, B, C)) break;
#define BSP_EEPROM_WRITE(A, B, C) \
    if (APP_API_STATUS_OK != modbus_write_eeprom(A, B, C)) break;

        err = modbus_read_eeprom(MODBUS_NVM_ADC_0_SCALE_FACTOR,
                                 (uint8_t *)&hrRegs->adc_0_scale_factor,
                                 sizeof(float));
        if (err != APP_API_STATUS_OK)
        {
            LOG_INF(
                "[Modbus] EEPROM uninitialized. Using "
                "default calibration.");
            BSP_EEPROM_WRITE(MODBUS_NVM_ADC_0_SCALE_FACTOR,
                             (uint8_t *)&hrRegs->adc_0_scale_factor,
                             sizeof(float));
            BSP_EEPROM_WRITE(MODBUS_NVM_ADC_0_OFFSET_TERM,
                             (uint8_t *)&hrRegs->adc_0_offset_term,
                             sizeof(float));
            BSP_EEPROM_WRITE(MODBUS_NVM_ADC_0_DEAD_ZONE,
                             (uint8_t *)&hrRegs->adc_0_dead_zone,
                             sizeof(float));

            BSP_EEPROM_WRITE(MODBUS_NVM_ADC_1_SCALE_FACTOR,
                             (uint8_t *)&hrRegs->adc_1_scale_factor,
                             sizeof(float));
            BSP_EEPROM_WRITE(MODBUS_NVM_ADC_1_OFFSET_TERM,
                             (uint8_t *)&hrRegs->adc_1_offset_term,
                             sizeof(float));
            BSP_EEPROM_WRITE(MODBUS_NVM_ADC_1_DEAD_ZONE,
                             (uint8_t *)&hrRegs->adc_1_dead_zone,
                             sizeof(float));

            BSP_EEPROM_WRITE(MODBUS_NVM_ADC_2_SCALE_FACTOR,
                             (uint8_t *)&hrRegs->adc_2_scale_factor,
                             sizeof(float));
            BSP_EEPROM_WRITE(MODBUS_NVM_ADC_2_OFFSET_TERM,
                             (uint8_t *)&hrRegs->adc_2_offset_term,
                             sizeof(float));
            BSP_EEPROM_WRITE(MODBUS_NVM_ADC_2_DEAD_ZONE,
                             (uint8_t *)&hrRegs->adc_2_dead_zone,
                             sizeof(float));

            BSP_EEPROM_WRITE(MODBUS_NVM_ADC_3_SCALE_FACTOR,
                             (uint8_t *)&hrRegs->adc_3_scale_factor,
                             sizeof(float));
            BSP_EEPROM_WRITE(MODBUS_NVM_ADC_3_OFFSET_TERM,
                             (uint8_t *)&hrRegs->adc_3_offset_term,
                             sizeof(float));
            BSP_EEPROM_WRITE(MODBUS_NVM_ADC_3_DEAD_ZONE,
                             (uint8_t *)&hrRegs->adc_3_dead_zone,
                             sizeof(float));

            /* Reset err to OK so we don't print the generic failure message
             * below */
            err = BSP_OK;
            break;
        }

        BSP_EEPROM_READ(MODBUS_NVM_ADC_0_OFFSET_TERM,
                        (uint8_t *)&hrRegs->adc_0_offset_term, sizeof(float));
        BSP_EEPROM_READ(MODBUS_NVM_ADC_0_DEAD_ZONE,
                        (uint8_t *)&hrRegs->adc_0_dead_zone, sizeof(float));

        BSP_EEPROM_READ(MODBUS_NVM_ADC_1_SCALE_FACTOR,
                        (uint8_t *)&hrRegs->adc_1_scale_factor, sizeof(float));
        BSP_EEPROM_READ(MODBUS_NVM_ADC_1_OFFSET_TERM,
                        (uint8_t *)&hrRegs->adc_1_offset_term, sizeof(float));
        BSP_EEPROM_READ(MODBUS_NVM_ADC_1_DEAD_ZONE,
                        (uint8_t *)&hrRegs->adc_1_dead_zone, sizeof(float));

        BSP_EEPROM_READ(MODBUS_NVM_ADC_2_SCALE_FACTOR,
                        (uint8_t *)&hrRegs->adc_2_scale_factor, sizeof(float));
        BSP_EEPROM_READ(MODBUS_NVM_ADC_2_OFFSET_TERM,
                        (uint8_t *)&hrRegs->adc_2_offset_term, sizeof(float));
        BSP_EEPROM_READ(MODBUS_NVM_ADC_2_DEAD_ZONE,
                        (uint8_t *)&hrRegs->adc_2_dead_zone, sizeof(float));

        BSP_EEPROM_READ(MODBUS_NVM_ADC_3_SCALE_FACTOR,
                        (uint8_t *)&hrRegs->adc_3_scale_factor, sizeof(float));
        BSP_EEPROM_READ(MODBUS_NVM_ADC_3_OFFSET_TERM,
                        (uint8_t *)&hrRegs->adc_3_offset_term, sizeof(float));
        BSP_EEPROM_READ(MODBUS_NVM_ADC_3_DEAD_ZONE,
                        (uint8_t *)&hrRegs->adc_3_dead_zone, sizeof(float));

        if (BSP_OK != modbus_read_eeprom(MODBUS_NVM_SNTP_SERVER_IP,
                                         (uint8_t *)&hrRegs->sntp_server_ip,
                                         sizeof(uint32_t)))
        {
            LOG_INF("[Modbus] SNTP IP not in EEPROM, using default.");
        }

        err = BSP_OK;

#undef BSP_EEPROM_READ
#undef BSP_EEPROM_WRITE
    } while (0);

    if (BSP_OK != err)
    {
        LOG_ERR("[Modbus] Failed to read/write calibration data from EEPROM!!");
    }

    LOG_INF("[Modbus] registers initialized");

    /* Print calibration values in use after EEPROM load (or defaults on virgin
     * flash) */
    LOG_INF("[Modbus] Calibration values:");
    LOG_INF("[Modbus]   ADC0: scale=%.6f  offset=%.6f  dead_zone=%.6f",
            (double)hrRegs->adc_0_scale_factor,
            (double)hrRegs->adc_0_offset_term, (double)hrRegs->adc_0_dead_zone);
    LOG_INF("[Modbus]   ADC1: scale=%.6f  offset=%.6f  dead_zone=%.6f",
            (double)hrRegs->adc_1_scale_factor,
            (double)hrRegs->adc_1_offset_term, (double)hrRegs->adc_1_dead_zone);
    LOG_INF("[Modbus]   ADC2: scale=%.6f  offset=%.6f  dead_zone=%.6f",
            (double)hrRegs->adc_2_scale_factor,
            (double)hrRegs->adc_2_offset_term, (double)hrRegs->adc_2_dead_zone);
    LOG_INF("[Modbus]   ADC3: scale=%.6f  offset=%.6f  dead_zone=%.6f",
            (double)hrRegs->adc_3_scale_factor,
            (double)hrRegs->adc_3_offset_term, (double)hrRegs->adc_3_dead_zone);

    HAL_IWDG_Refresh(&hiwdg);

    ULONG actual_flags = 0UL;

    (void)tx_event_flags_set(&AppTask_TaskInitDoneEvent,
                             APPTASK_MODBUS_TASK_EVENT_MASK, TX_OR);
    (void)tx_event_flags_get(&AppTask_TaskInitDoneEvent,
                             APPTASK_ALL_TASK_EVENT_MASK, TX_AND, &actual_flags,
                             TX_WAIT_FOREVER);

    LcdManager_UpdateModbusDeviceAddress(s_modbus_unit_id);

    initDigitalOutputCoilsValues = 0x0;
    if (BSP_OK == BSP_I2CDO_Read(&initDigitalOutputCoilsValues))
    {
        /*
         * Corrects endianness issue N-02.
         * The 16-bit value from the I2C I/O expander is explicitly
         * unpacked into a 2-byte array to match the Modbus coil packing
         * order (little-endian: byte 0 = coils 0-7, byte 1 = coils 8-15).
         * This avoids an undefined-behavior pointer cast and makes the
         * byte order explicit.
         */
        uint8_t coils[2] = {(uint8_t)(initDigitalOutputCoilsValues & 0xFFU),
                            (uint8_t)(initDigitalOutputCoilsValues >> 8)};
        modbus_cb_write_multiple_coils(0, 16, coils);
    }

    /* Wait for network to be enabled */
    do
    {
        isTcpReady = NetworkSync_WaitForTcpReady();
        HAL_IWDG_Refresh(&hiwdg);
    } while (!isTcpReady);

    /* Start the Modbus TCP server */
    modbus_tcp_server_thread(NULL);

    /* Should not reach here */
    for (;;)
    {
        tx_thread_sleep(TX_MS_TO_TICKS(1000));
    }
}

void App_ModbusThread_AbortAllConnections()
{
    /*
        PANIC: application is about to reset. This runs from the IWDG
        early-wakeup interrupt, where NetX Duo calls are not permitted, so it
        only raises a flag. The Modbus thread observes the flag within
        MODBUS_RECV_POLL_MS and performs the disconnect in thread context.
    */
    if (NULL != s_active_socket)
    {
        s_abort_requested = true;
    }
}

uint8_t App_GetModbusId() { return s_modbus_unit_id; }
char   *App_GetModbusIdString() { return s_modbus_unit_id_string; }

/* ==========================================================================
 * Private Functions
 * ========================================================================== */

/**
 * @brief Modbus TCP server main thread (native NetX Duo TCP, single client)
 *
 * Sequence: create socket (once) -> listen on MODBUS_TCP_PORT -> accept (1 s
 * timeout, refreshes the watchdog) -> serve the client -> disconnect ->
 * unaccept -> relisten.
 */
static void modbus_tcp_server_thread(void *arg)
{
    UINT status;

    (void)arg;

    /* The socket object is created once and reused for every connection. */
    while (!s_socket_created)
    {
        status = nx_tcp_socket_create(&NetX_IpInstance, &s_modbus_socket,
                                      "Modbus TCP Socket", NX_IP_NORMAL,
                                      NX_FRAGMENT_OKAY, NX_IP_TIME_TO_LIVE,
                                      MODBUS_TCP_WINDOW_SIZE, NX_NULL, NX_NULL);
        if (NX_SUCCESS == status)
        {
            s_socket_created = true;
        }
        else
        {
            LOG_ERR(
                "[Modbus] nx_tcp_socket_create failed (%u). Retrying in 5s.",
                (unsigned int)status);
            tx_thread_sleep(TX_MS_TO_TICKS(MODBUS_LISTEN_RETRY_MS));
        }
    }

    for (;;)
    {
        if (!s_is_listening)
        {
            status = nx_tcp_server_socket_listen(
                &NetX_IpInstance, MODBUS_TCP_PORT, &s_modbus_socket,
                MODBUS_LISTEN_QUEUE_SIZE, NX_NULL);
            if (NX_SUCCESS != status)
            {
                LOG_ERR(
                    "[Modbus] Failed to listen on port %u (%u). Retrying in "
                    "5s.",
                    MODBUS_TCP_PORT, (unsigned int)status);
                HAL_IWDG_Refresh(&hiwdg);
                tx_thread_sleep(TX_MS_TO_TICKS(MODBUS_LISTEN_RETRY_MS));
                continue;
            }
            s_is_listening = true;
            LOG_INF("[Modbus] TCP Server listening on port %u",
                    MODBUS_TCP_PORT);
        }

        status = nx_tcp_server_socket_accept(
            &s_modbus_socket, TX_MS_TO_TICKS(MODBUS_ACCEPT_TIMEOUT_MS));

        if (NX_SUCCESS == status)
        {
            LOG_INF("[Modbus] New connection accepted");

            s_abort_requested = false;
            s_active_socket   = &s_modbus_socket;
            modbus_handle_connection(&s_modbus_socket);
            s_active_socket = NULL;

            /* Graceful close; the peer may already have closed, so the
             * return value is intentionally ignored. */
            (void)nx_tcp_socket_disconnect(
                &s_modbus_socket, TX_MS_TO_TICKS(MODBUS_CLOSE_TIMEOUT_MS));
            (void)nx_tcp_server_socket_unaccept(&s_modbus_socket);

            status = nx_tcp_server_socket_relisten(
                &NetX_IpInstance, MODBUS_TCP_PORT, &s_modbus_socket);
            /* NX_CONNECTION_PENDING means a client is already queued on this
             * socket (documented as a successful status). Keep the listener
             * armed; the next nx_tcp_server_socket_accept() picks it up. */
            if ((NX_SUCCESS != status) && (NX_CONNECTION_PENDING != status))
            {
                LOG_ERR("[Modbus] Relisten failed (%u). Re-arming listener.",
                        (unsigned int)status);
                (void)nx_tcp_server_socket_unlisten(&NetX_IpInstance,
                                                    MODBUS_TCP_PORT);
                s_is_listening = false;
            }

            LOG_INF("[Modbus] Connection closed");
        }
        else if (NX_NOT_LISTEN_STATE == status)
        {
            /* Listener lost its state: tear it down and re-listen. */
            LOG_ERR("[Modbus] Accept error (%u). Resetting listener.",
                    (unsigned int)status);
            (void)nx_tcp_server_socket_unlisten(&NetX_IpInstance,
                                                MODBUS_TCP_PORT);
            s_is_listening = false;
        }
        else if (NX_NOT_CONNECTED == status)
        {
            /* Accept wait expired with no client: the normal idle path. The
             * accept call already waited MODBUS_ACCEPT_TIMEOUT_MS, so loop
             * straight back without the error-retry sleep. */
            HAL_IWDG_Refresh(&hiwdg);
        }
        else
        {
            /* Genuine unexpected error. Refresh the watchdog and back off so a
             * persistent error cannot spin the thread. */
            LOG_ERR("[Modbus] Accept failed (%u). Retrying in 5s.",
                    (unsigned int)status);
            HAL_IWDG_Refresh(&hiwdg);
            tx_thread_sleep(TX_MS_TO_TICKS(MODBUS_LISTEN_RETRY_MS));
        }
    }
}

/**
 * @brief Handle a single Modbus TCP connection
 *
 * Receives NX_PACKET chains, copies them into s_rx_buffer, processes every
 * complete ADU and sends each response. Returns when the peer closes, the
 * connection goes idle for MODBUS_RECV_TIMEOUT_MS, or a send fails.
 */
static void modbus_handle_connection(NX_TCP_SOCKET *socket_ptr)
{
    NX_PACKET *packet_ptr = NULL;
    UINT       status;
    uint16_t   total_len = 0U;
    uint32_t   idle_time = 0U;

    while (1)
    {
        HAL_IWDG_Refresh(&hiwdg);

        if (s_abort_requested)
        {
            /* Thread context: NetX Duo calls are safe here. The ISR only set
             * the flag. NX_NO_WAIT so the thread does not block before reset. */
            LOG_WRN("[Modbus] Abort requested (watchdog early wakeup).");
            (void)nx_tcp_socket_disconnect(socket_ptr, NX_NO_WAIT);
            break;
        }

        status = nx_tcp_socket_receive(socket_ptr, &packet_ptr,
                                       TX_MS_TO_TICKS(MODBUS_RECV_POLL_MS));

        if (NX_SUCCESS == status)
        {
            ULONG packet_len = 0UL;
            ULONG copied     = 0UL;

            idle_time = 0U; /* Reset idle time */

            if (NULL == packet_ptr)
            {
                LOG_ERR("[Modbus] Receive returned no packet. Closing.");
                break;
            }

            (void)nx_packet_length_get(packet_ptr, &packet_len);

            /* Overflow check against the full receive buffer before copying.
             * The whole chain is copied by nx_packet_data_retrieve(). */
            if (((ULONG)total_len + packet_len) > (ULONG)sizeof(s_rx_buffer))
            {
                LOG_ERR(
                    "[Modbus] RX buffer overflow. Dropping oversized "
                    "frame.");
                total_len = 0U; /* Reset for next frame */
                nx_packet_release(packet_ptr);
                continue;
            }

            status = nx_packet_data_retrieve(packet_ptr,
                                             &s_rx_buffer[total_len], &copied);
            /* Ownership: the packet is released here, after the copy. */
            nx_packet_release(packet_ptr);
            if (NX_SUCCESS != status)
            {
                LOG_ERR("[Modbus]: Packet retrieve error: %u",
                        (unsigned int)status);
                total_len = 0U;
                continue;
            }

            total_len = (uint16_t)(total_len + (uint16_t)copied);

            status = modbus_process_rx_buffer(socket_ptr, &total_len);
            if (NX_SUCCESS != status)
            {
                break; /* Send failed: close the connection */
            }
        }
        else if (NX_NOT_CONNECTED == status)
        {
            LOG_INF("[Modbus] Connection closed by peer.");
            break;
        }
        else
        {
            /* Receive wait expired without data (expected when idle). */
            idle_time += MODBUS_RECV_POLL_MS;
            if (idle_time >= MODBUS_RECV_TIMEOUT_MS)
            {
                if (total_len > 0U)
                {
                    LOG_WRN(
                        "[Modbus] Discarding partial frame on timeout (%u "
                        "bytes)",
                        total_len);
                    total_len = 0U;
                }

                LOG_INF("[Modbus] Idle timeout reached. Closing connection.");
                break;
            }
        }
    }
}

/**
 * @brief Process every complete ADU in s_rx_buffer and send the responses
 *
 * @param[in]     socket_ptr  Connected socket to reply on
 * @param[in,out] total_len_ptr Bytes currently held in s_rx_buffer; updated
 *                              to the number of unprocessed (partial) bytes
 * @return NX_SUCCESS, or the NetX status of a failed send
 */
static UINT modbus_process_rx_buffer(NX_TCP_SOCKET *socket_ptr,
                                     uint16_t      *total_len_ptr)
{
    UINT status = NX_SUCCESS;

    while (*total_len_ptr >= 6U)
    {
        uint16_t expected_len =
            (uint16_t)((uint16_t)((s_rx_buffer[4] << 8) | s_rx_buffer[5]) + 6U);

        if (expected_len > sizeof(s_rx_buffer))
        {
            LOG_ERR("[Modbus] Expected length %u exceeds max %u. Dropping.",
                    expected_len, (unsigned int)sizeof(s_rx_buffer));
            *total_len_ptr = 0U;
            break;
        }

        if (*total_len_ptr < expected_len)
        {
            /* Incomplete frame: wait for more data */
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
            if (NX_SUCCESS != status)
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

        /* Handle remaining bytes (pipelined ADUs) */
        if (*total_len_ptr > expected_len)
        {
            uint16_t remaining = (uint16_t)(*total_len_ptr - expected_len);
            memmove(s_rx_buffer, &s_rx_buffer[expected_len], remaining);
            *total_len_ptr = remaining;
        }
        else
        {
            /* Reset for next frame */
            *total_len_ptr = 0U;
        }
    }

    return status;
}

/**
 * @brief Send one response ADU on the connected socket
 *
 * Copies the bytes into a TCP packet from NetX_PacketPool0 and hands it to
 * nx_tcp_socket_send(). Ownership: NetX takes the packet only on NX_SUCCESS
 * (the send macro NULLs packet_ptr in that case). On any failure the packet
 * is still owned here and is released, otherwise the 9-packet pool leaks.
 */
static UINT modbus_send_response(NX_TCP_SOCKET *socket_ptr, const uint8_t *data,
                                 uint16_t len)
{
    NX_PACKET *packet_ptr = NULL;
    UINT       status;

    status = nx_packet_allocate(&NetX_PacketPool0, &packet_ptr, NX_TCP_PACKET,
                                TX_MS_TO_TICKS(MODBUS_PACKET_WAIT_MS));
    if (NX_SUCCESS != status)
    {
        return status;
    }

    status = nx_packet_data_append(packet_ptr, (VOID *)data, (ULONG)len,
                                   &NetX_PacketPool0,
                                   TX_MS_TO_TICKS(MODBUS_PACKET_WAIT_MS));
    if (NX_SUCCESS != status)
    {
        nx_packet_release(packet_ptr);
        return status;
    }

    status = nx_tcp_socket_send(socket_ptr, packet_ptr,
                                TX_MS_TO_TICKS(MODBUS_PACKET_WAIT_MS));
    if (NX_SUCCESS != status)
    {
        /* Ownership was not transferred; release to return it to the pool.
         * packet_ptr is NULL only after a successful send, so guard on it. */
        if (NULL != packet_ptr)
        {
            (void)nx_packet_release(packet_ptr);
        }
        LOG_ERR("[Modbus] nx_tcp_socket_send failed (%u)",
                (unsigned int)status);
    }

    return status;
}

/**
 * @brief Process a Modbus TCP request and generate response
 */
static modbus_error_t modbus_process_request(const uint8_t *request,
                                             uint16_t       request_len,
                                             uint8_t       *response,
                                             uint16_t      *response_len)
{
    /* These static variables are used to avoid large stack allocations. This is
     * only safe because the server is single-threaded and handles one
     * connection at a time. If multi-threaded connection handling is added,
     * these must be allocated per-connection. */
    static modbus_adu_t request_adu;
    static modbus_adu_t response_adu;
    static modbus_pdu_t response_pdu;
    modbus_error_t      err;
    modbus_exception_t  exception = MODBUS_EXCEPTION_NONE;

    /* Parse the TCP frame */
    err = modbus_tcp_parse_frame(request, request_len, &request_adu);
    if (err != MODBUS_OK)
    {
        LOG_ERR("[Modbus]: Frame parse error: %d", (int)err);
        return err;
    }

    /* Check unit ID (0 = broadcast, or match our ID) */
    if ((request_adu.unit_id != 0U) &&
        (request_adu.unit_id != s_modbus_unit_id))
    {
        /* Not for us - silently ignore (no response per Modbus spec) */
        *response_len = 0U;
        return MODBUS_OK;
    }

    /* Initialize response PDU */
    (void)memset(&response_pdu, 0, sizeof(response_pdu));

    /* Guard all shared register access performed by the callbacks below
     * (BUG-04). The lock is released on every exit path from here on. */
    RegisterLock_Acquire();

    /* Process based on function code */
    switch (request_adu.pdu.function_code)
    {
        case MODBUS_FC_READ_COILS:
        {
            uint16_t       start_address;
            uint16_t       quantity;
            static uint8_t coil_values[256];

            err = modbus_pdu_decode_read_bits_request(
                &request_adu.pdu, &start_address, &quantity);
            if (err == MODBUS_OK)
            {
                exception =
                    modbus_cb_read_coils(start_address, quantity, coil_values);
                if (exception == MODBUS_EXCEPTION_NONE)
                {
                    err = modbus_pdu_encode_read_bits_response(
                        &response_pdu, MODBUS_FC_READ_COILS, coil_values,
                        quantity);
                }
            }
            break;
        }

        case MODBUS_FC_READ_DISCRETE_INPUTS:
        {
            uint16_t       start_address;
            uint16_t       quantity;
            static uint8_t input_values[256];

            err = modbus_pdu_decode_read_bits_request(
                &request_adu.pdu, &start_address, &quantity);
            if (err == MODBUS_OK)
            {
                exception = modbus_cb_read_discrete_inputs(
                    start_address, quantity, input_values);
                if (exception == MODBUS_EXCEPTION_NONE)
                {
                    err = modbus_pdu_encode_read_bits_response(
                        &response_pdu, MODBUS_FC_READ_DISCRETE_INPUTS,
                        input_values, quantity);
                }
            }
            break;
        }

        case MODBUS_FC_READ_HOLDING_REGISTERS:
        {
            uint16_t        start_address;
            uint16_t        quantity;
            static uint16_t register_values[125];

            err = modbus_pdu_decode_read_registers_request(
                &request_adu.pdu, &start_address, &quantity);
            if (err == MODBUS_OK)
            {
                exception = modbus_cb_read_holding_registers(
                    start_address, quantity, register_values);
                if (exception == MODBUS_EXCEPTION_NONE)
                {
                    err = modbus_pdu_encode_read_registers_response(
                        &response_pdu, MODBUS_FC_READ_HOLDING_REGISTERS,
                        register_values, quantity);
                }
            }
            break;
        }

        case MODBUS_FC_READ_INPUT_REGISTERS:
        {
            uint16_t        start_address;
            uint16_t        quantity;
            static uint16_t register_values[125];

            err = modbus_pdu_decode_read_registers_request(
                &request_adu.pdu, &start_address, &quantity);
            if (err == MODBUS_OK)
            {
                exception = modbus_cb_read_input_registers(
                    start_address, quantity, register_values);
                if (exception == MODBUS_EXCEPTION_NONE)
                {
                    err = modbus_pdu_encode_read_registers_response(
                        &response_pdu, MODBUS_FC_READ_INPUT_REGISTERS,
                        register_values, quantity);
                }
            }
            break;
        }

        case MODBUS_FC_WRITE_SINGLE_COIL:
        {
            uint16_t address;
            bool     value;

            err = modbus_pdu_decode_write_single_coil_request(&request_adu.pdu,
                                                              &address, &value);
            if (err == MODBUS_OK)
            {
                exception = modbus_cb_write_single_coil(address, value);
                if (exception == MODBUS_EXCEPTION_NONE)
                {
                    uint16_t coil_value = value ? 0xFF00U : 0x0000U;
                    err = modbus_pdu_encode_write_single_response(
                        &response_pdu, MODBUS_FC_WRITE_SINGLE_COIL, address,
                        coil_value);
                }
            }
            break;
        }

        case MODBUS_FC_WRITE_SINGLE_REGISTER:
        {
            uint16_t address;
            uint16_t value;

            err = modbus_pdu_decode_write_single_register_request(
                &request_adu.pdu, &address, &value);
            if (err == MODBUS_OK)
            {
                exception = modbus_cb_write_single_register(address, value);
                if (exception == MODBUS_EXCEPTION_NONE)
                {
                    err = modbus_pdu_encode_write_single_response(
                        &response_pdu, MODBUS_FC_WRITE_SINGLE_REGISTER, address,
                        value);
                }
            }
            break;
        }

        case MODBUS_FC_WRITE_MULTIPLE_COILS:
        {
            uint16_t       start_address;
            uint16_t       quantity;
            const uint8_t *values;

            err = modbus_pdu_decode_write_multiple_coils_request(
                &request_adu.pdu, &start_address, &quantity, &values);
            if (err == MODBUS_OK)
            {
                exception = modbus_cb_write_multiple_coils(start_address,
                                                           quantity, values);
                if (exception == MODBUS_EXCEPTION_NONE)
                {
                    err = modbus_pdu_encode_write_multiple_response(
                        &response_pdu, MODBUS_FC_WRITE_MULTIPLE_COILS,
                        start_address, quantity);
                }
            }
            break;
        }

        case MODBUS_FC_WRITE_MULTIPLE_REGISTERS:
        {
            uint16_t        start_address;
            uint16_t        quantity;
            static uint16_t values[123];

            err = modbus_pdu_decode_write_multiple_registers_request(
                &request_adu.pdu, &start_address, &quantity, values, 123U);
            if (err == MODBUS_OK)
            {
                exception = modbus_cb_write_multiple_registers(
                    start_address, quantity, values);
                if (exception == MODBUS_EXCEPTION_NONE)
                {
                    err = modbus_pdu_encode_write_multiple_response(
                        &response_pdu, MODBUS_FC_WRITE_MULTIPLE_REGISTERS,
                        start_address, quantity);
                }
            }
            break;
        }

        default:
            exception = MODBUS_EXCEPTION_ILLEGAL_FUNCTION;
            break;
    }

    /* Build exception response if needed */
    if (exception != MODBUS_EXCEPTION_NONE)
    {
        err = modbus_pdu_encode_exception(
            &response_pdu, request_adu.pdu.function_code, exception);
    }

    /* Done touching shared register data — release the lock. */
    RegisterLock_Release();

    if (err != MODBUS_OK)
    {
        return err;
    }

    /* Build response ADU */
    response_adu.transaction_id = request_adu.transaction_id;
    response_adu.protocol_id    = 0U;
    response_adu.unit_id        = s_modbus_unit_id;
    response_adu.pdu            = response_pdu;

    /* Build TCP frame */
    err = modbus_tcp_build_frame(&response_adu, response,
                                 MODBUS_TCP_MAX_ADU_SIZE, response_len);

    return err;
}

static uint32_t modbus_write_eeprom(uint16_t             address,
                                    const uint8_t *const value, size_t len)
{
    uint32_t      ret = APP_API_STATUS_OK;
    bsp_error_t   err;
    eeprom_data_t data;
    size_t        i;

    if ((len > sizeof(data.u8)) || (value == NULL))
    {
        ret = APP_API_STATUS_ERROR;
    }
    else
    {
        /* MISRA prefers avoiding memcpy for critical systems to prevent
           unbounded memory access. Using a loop is more predictable. */
        for (i = 0U; i < len; i++)
        {
            data.u8[i] = value[i];
        }

        err = BSP_EEPROM_Write(address, &data);

        if (err != BSP_OK)
        {
            ret = APP_API_STATUS_ERROR;
        }
    }

    return ret;
}

static uint32_t modbus_read_eeprom(uint16_t address, uint8_t *const value,
                                   size_t len)
{
    uint32_t      ret = APP_API_STATUS_OK;
    bsp_error_t   err;
    eeprom_data_t data;
    size_t        i;

    if (((len > sizeof(data.u8)) || (value == NULL)))
    {
        ret = APP_API_STATUS_ERROR;
    }
    else
    {
        err = BSP_EEPROM_Read(address, &data);

        if (err == BSP_OK)
        {
            for (i = 0U; i < len; i++)
            {
                value[i] = data.u8[i];
            }
        }
        else
        {
            ret = APP_API_STATUS_ERROR;
        }
    }

    return ret;
}
