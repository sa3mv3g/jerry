# ==========================================================================
# THREADX-OS Configuration (must be set BEFORE FetchContent_MakeAvailable)
# ==========================================================================

set(THREADX_ARCH "cortex_m33" CACHE STRING "" FORCE)
set(THREADX_TOOLCHAIN "gnu" CACHE STRING "" FORCE)

# Point ThreadX's built-in custom-config mechanism at the project's user config
# file. ThreadX's top-level CMakeLists.txt honours TX_USER_FILE: it copies the
# referenced file into <build>/custom_inc/tx_user.h, adds custom_inc to the
# threadx library target's include path, and defines TX_INCLUDE_USER_DEFINE_FILE
# on that target. Setting this here (before FetchContent_MakeAvailable) ensures
# both the ThreadX library and jerry_app are built from the SAME tx_user.h,
# eliminating config skew between app and library.
set(TX_USER_FILE "${CMAKE_CURRENT_SOURCE_DIR}/inc/tx_user.h" CACHE FILEPATH "" FORCE)
