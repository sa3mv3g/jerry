if(VENDOR STREQUAL "stm" OR "$ENV{VENDOR}" STREQUAL "stm")

    set(APP_SOURCES ${APP_SOURCES}
                    ${BSP_DIR}/stm/bsp.c
                    ${BSP_DIR}/stm/bsp_i2c/bsp_i2c.c
                    ${BSP_DIR}/stm/bsp_i2c/bsp_i2c_do/bsp_i2c_do.c
                    ${BSP_DIR}/stm/bsp_i2c/bsp_i2c_lcd/bsp_i2c_lcd.c
                    ${BSP_DIR}/stm/bsp_SinePwm/bsp_sinepwm.c
                    ${BSP_DIR}/lan8742/lan8742.c
                    ${BSP_DIR}/stm/nx_port/nx_stm32_eth_driver.c
                    ${BSP_DIR}/stm/nx_port/lan8742/nx_stm32_phy_driver.c
                    PARENT_SCOPE
    )

    set(APP_INCLUDE_DIRECTORIES ${APP_INCLUDE_DIRECTORIES}
                    ${BSP_DIR}/stm/bsp_i2c/
                    ${BSP_DIR}/lan8742/
                    ${BSP_DIR}/stm/nx_port/
                    PARENT_SCOPE
    )

    add_subdirectory(${BSP_DIR}/stm/stm32h563)

    set(BSP_LIBRARY_NAME "stm32h563_bsp")
else()
    message(FATAL_ERROR "Unsupported Vendor: ${VENDOR}")
endif()

# This allows all other libraries to just link to "bsp_interface"
# the intention is that, irrespective of underneath bsp lib,
# app will only include bsp_interface. bsp_interface is now a common
# interface.

add_library(bsp_interface INTERFACE)
target_link_libraries(bsp_interface INTERFACE ${BSP_LIBRARY_NAME})