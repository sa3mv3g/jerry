# ==========================================================================
# THREADX-OS Configuration (must be set BEFORE FetchContent_MakeAvailable)
# ==========================================================================

set(THREADX_ARCH "cortex_m33" CACHE STRING "" FORCE)
set(THREADX_TOOLCHAIN "gnu" CACHE STRING "" FORCE)
set(TX_USER_FILE "${CMAKE_CURRENT_SOURCE_DIR}/inc/tx_user.h" CACHE FILEPATH "" FORCE)

set(NXD_ENABLE_FILE_SERVERS OFF CACHE BOOL "" FORCE)
set(NX_USER_FILE "${CMAKE_CURRENT_SOURCE_DIR}/inc/nx_user.h" CACHE FILEPATH "" FORCE)
