#include "bsp_i2c.h"

#include <stddef.h>
#include <string.h>

#include "bsp.h"
#include "main.h"
#include "tx_api.h"

/* ========================================================================== */
/*                 Private Definitions and Macros                             */
/* ========================================================================== */
#define SEMPHR_TIMEOUT          (100U)
#define BSP_I2C_MS_TO_TICKS(ms) (((ms) * TX_TIMER_TICKS_PER_SECOND) / 1000U)

/* ========================================================================== */
/*                 Private Typedefs                                           */
/* ========================================================================== */

/* ========================================================================== */
/*                 Private Function Prototype                                 */
/* ========================================================================== */

/* ========================================================================== */
/*                 Private Variable Declaration                               */
/* ========================================================================== */
static TX_MUTEX               BSP_I2C4_Mutex;
static BSP_I2C_Target_State_t BSP_I2C4_BusStatus;
static TX_SEMAPHORE           BSP_I2C4_TxSemaphore;

/* ========================================================================== */
/*                 Public Functions                                           */
/* ========================================================================== */

void BSP_I2C_Controller_MutexInit(void)
{
    (void)tx_mutex_create(&BSP_I2C4_Mutex, "I2C4_CTRL", TX_INHERIT);
}

UINT BSP_I2C_Controller_MutexLock(void)
{
    UINT status = (UINT)TX_SUCCESS;

    if (tx_thread_identify() != TX_NULL)
    {
        status =
            tx_mutex_get(&BSP_I2C4_Mutex, BSP_I2C_MS_TO_TICKS(SEMPHR_TIMEOUT));
    }

    return status;
}

void BSP_I2C_Controller_MutexUnlock(void)
{
    if (tx_thread_identify() != TX_NULL)
    {
        (void)tx_mutex_put(&BSP_I2C4_Mutex);
    }
}

bsp_error_t BSP_I2C_Target_ParamsInit(BSP_I2C_Target_State_t *statePtr)
{
    bsp_error_t ret = BSP_OK;

    if (statePtr == NULL)
    {
        ret = BSP_ERROR;
    }
    else
    {
        memset(statePtr, 0, sizeof(BSP_I2C_Target_State_t));
    }

    return ret;
}

bsp_error_t BSP_I2C_Target_Init(BSP_I2C_Target_State_t *statePtr)
{
    bsp_error_t ret = BSP_OK;

    if (statePtr == NULL)
    {
        ret = BSP_ERROR;
    }
    else
    {
        statePtr->presentState = BSP_I2C_TARGET_STATE_INIT;
    }

    return ret;
}

bsp_error_t BSP_I2C_Target_Connect(BSP_I2C_Target_State_t *statePtr)
{
    bsp_error_t ret = BSP_OK;

    if (statePtr == NULL)
    {
        ret = BSP_ERROR;
    }
    else
    {
        statePtr->presentState = BSP_I2C_TARGET_STATE_CONN;
    }

    return ret;
}

bsp_error_t BSP_I2C_Target_Disconnect(BSP_I2C_Target_State_t *statePtr)
{
    bsp_error_t ret = BSP_OK;

    if (statePtr == NULL)
    {
        ret = BSP_ERROR;
    }
    else
    {
        statePtr->presentState = BSP_I2C_TARGET_STATE_DISCON;
    }

    return ret;
}

bsp_error_t BSP_I2C_Target_GetState(BSP_I2C_Target_State_t *statePtr,
                                    uint32_t               *valuePtr)
{
    bsp_error_t ret = BSP_OK;

    if ((statePtr == NULL) || (valuePtr == NULL))
    {
        ret = BSP_ERROR;
    }
    else
    {
        *valuePtr = statePtr->presentState;
    }

    return ret;
}

bsp_error_t BSP_I2C_Init(void)
{
    bsp_error_t   ret;
    GPIO_PinState sclState;
    GPIO_PinState sdaState;

    (void)tx_semaphore_create(&BSP_I2C4_TxSemaphore, "I2C4_TX", 0U);

    BSP_I2C_Target_Init(&BSP_I2C4_BusStatus);

    /* Manually check if SDA/SCL are HIGH (idle)
       If they are LOW, the bus is grounded or damaged.
    */
    sclState = HAL_GPIO_ReadPin(I2C4_SCL_GPIO_Port, I2C4_SCL_Pin);
    sdaState = HAL_GPIO_ReadPin(I2C4_SDA_GPIO_Port, I2C4_SDA_Pin);
    if ((sclState == GPIO_PIN_RESET) || (sdaState == GPIO_PIN_RESET))
    {
        BSP_I2C_Target_Disconnect(&BSP_I2C4_BusStatus);
        ret = BSP_ERROR;  // Bus is pulled low (shorted)
    }
    else
    {
        BSP_I2C_Target_Connect(&BSP_I2C4_BusStatus);
        ret = BSP_I2CDO_init();
        if (ret == BSP_OK)
        {
            ret = BSP_I2C_LcdInit();
        }
    }

    return ret;
}

uint32_t BSP_I2C_GetBusStatus(void)
{
    uint32_t ret = 0;
    BSP_I2C_Target_GetState(&BSP_I2C4_BusStatus, &ret);
    return ret;
}

HAL_StatusTypeDef I2C_WriteData_Async(I2C_HandleTypeDef *hi2c,
                                      uint16_t DevAddress, uint8_t *pData,
                                      uint16_t Size)
{
    HAL_StatusTypeDef status;

    status = HAL_I2C_Master_Transmit_IT(hi2c, DevAddress, pData, Size);

    if (status == HAL_OK)
    {
        if (tx_semaphore_get(&BSP_I2C4_TxSemaphore, BSP_I2C_MS_TO_TICKS(100)) ==
            TX_SUCCESS)
        {
            status = HAL_OK;
        }
        else
        {
            status = HAL_TIMEOUT;
        }
    }

    return status;
}

void HAL_I2C_MasterTxCpltCallback(I2C_HandleTypeDef *hi2c)
{
    if (hi2c->Instance == I2C4)
    {
        (void)tx_semaphore_put(&BSP_I2C4_TxSemaphore);
    }
}

void HAL_I2C_ErrorCallback(I2C_HandleTypeDef *hi2c)
{
    if (hi2c->Instance == I2C4)
    {
        (void)tx_semaphore_put(&BSP_I2C4_TxSemaphore);
    }
}