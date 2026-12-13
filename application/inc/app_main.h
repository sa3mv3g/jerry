#ifndef APP_MAIN_H
#define APP_MAIN_H

#include <stdbool.h>
#include <stdint.h>

#include "nx_api.h"

#define APP_API_STATUS_OK    (0U)
#define APP_API_STATUS_ERROR (1U)

#define APP_MODBUSID_STR_MAX_SZ_BYTES (4U)

extern NX_IP          NetX_IpInstance;
extern NX_PACKET_POOL NetX_PacketPool0;

uint8_t App_GetModbusId(void);
char*   App_GetModbusIdString(void);
void    App_ModbusThread_AbortAllConnections(void);

void BSP_TickHook(void);

#endif