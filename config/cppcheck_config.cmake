SET(CPPCHECK_REPORT_FILENAME_NOEXT cppcheck_report)

# 1. Find the cppcheck executable in the PATH
find_program(CPPCHECK_EXE NAMES cppcheck)

if(CPPCHECK_EXE)
    get_filename_component(CPPCHECK_BIN_DIR "${CPPCHECK_EXE}" DIRECTORY)
    get_filename_component(CPPCHECK_INSTALL_ROOT "${CPPCHECK_BIN_DIR}" DIRECTORY)
    set(CPPCHECK_ADDONS_DIR "${CPPCHECK_INSTALL_ROOT}/cppcheck/addons" CACHE PATH "Path to Cppcheck addons")
    message(STATUS "Cppcheck: Found executable at ${CPPCHECK_EXE}")
    message(STATUS "Cppcheck: Derived addon path: ${CPPCHECK_ADDONS_DIR}")
else()
    message(FATAL_ERROR "Cppcheck executable not found in PATH!")
endif()

# Option to enable MISRA and naming addons (requires cppcheck addons to be installed)
option(CPPCHECK_USE_ADDONS "Enable cppcheck MISRA and naming addons" OFF)

# Find Python executable for MISRA addon
# On Windows, 'py' launcher is preferred; on Unix, 'python3' or 'python'
if(WIN32)
    find_program(PYTHON_EXECUTABLE NAMES py python3 python)
else()
    find_program(PYTHON_EXECUTABLE NAMES python3 python)
endif()

if(PYTHON_EXECUTABLE)
    message(STATUS "Cppcheck: Found Python at ${PYTHON_EXECUTABLE}")
else()
    message(WARNING "Cppcheck: Python not found - MISRA addon will not work")
    set(PYTHON_EXECUTABLE "python" CACHE FILEPATH "Python executable for cppcheck addons")
endif()

# Prepare a Cppcheck-specific compile database where -isystem flags (used by
# ThreadX's CMake target_include_directories(... SYSTEM ...)) are rewritten to
# -I, because Cppcheck ignores both -isystem entries in compile_commands.json
# and CLI -I flags when --project=<compile_commands.json> is used.
set(CPPCHECK_COMPDB "${CMAKE_BINARY_DIR}/compile_commands_cppcheck.json")
set(CPPCHECK_PREPARE_SCRIPT "${CMAKE_BINARY_DIR}/prepare_cppcheck_compdb.cmake")
file(WRITE "${CPPCHECK_PREPARE_SCRIPT}"
"file(READ \"${CMAKE_BINARY_DIR}/compile_commands.json\" _compdb)
string(REPLACE \"-isystem \" \"-I\" _compdb \"\${_compdb}\")
file(WRITE \"${CPPCHECK_COMPDB}\" \"\${_compdb}\")
")

SET(CPPCHECK_CLI_ARGS
--enable=all
--suppress=missingIncludeSystem
--std=c11
--language=c
--platform=native
--inline-suppr
# File filters - only analyze application code (dependencies are excluded from MISRA/cppcheck)
--file-filter=*/application/src/*
--file-filter=*/application/inc/*
# Suppress all warnings from third-party dependencies (headers still get processed)
--suppress=*:*/application/dependencies/*
--suppress=*:*/application/bsp/stm/stm32h563/Drivers/*
--suppress=*:*/_deps/fcd_threadx_kernel-src/*
--suppress=*:*/_deps/fcd_threadx_kernel-build/*
--suppress=*:*/_deps/fcd_netxduo-src/*
--suppress=*:*/_deps/fcd_netxduo-build/*
--suppress=*:*/_deps/fcd_cmsis_dsp-src/*
--suppress=*:*/_deps/fcd_segger_rtt-src/*
--suppress=*:*/_deps/fcd_cmsis_6-src/*

# Suppress remaining vendor/BSP/generated headers
--suppress=*:*/application/bsp/stm/*
--suppress=*:*/application/bsp/lan8742/*
--suppress=*:*/application/src/generated/*

# Advisory rules that create high noise in embedded/RTOS code
--suppress=misra-c2012-2.5    # Unused macros (config & register headers)
--suppress=misra-c2012-8.7    # External linkage used in 1 TU (public APIs, RTOS hooks)
--suppress=misra-c2012-8.9    # Block scope for static stacks/buffers
--suppress=misra-c2012-15.5   # Single point of exit (guard returns)
--suppress=misra-c2012-19.2   # Unions (unpack_float_t, eeprom_data_t)
--suppress=unusedFunction     # Public APIs & RTOS/HAL hooks (_write, tx_application_define)

# Standard I/O (snprintf) allowed in formatting/logging modules
--suppress=misra-c2012-21.6:*/application/src/logging.c
--suppress=misra-c2012-21.6:*/application/src/lcd_manager.c
--suppress=misra-c2012-21.6:*/application/src/monitor_task.c

# Hardware register / VTOR pointer-to-integer casts in startup
--suppress=misra-c2012-11.4:*/application/src/main.c

# stdarg.h required for printf-style logging
--suppress=misra-c2012-17.1:*/application/src/logging.c

# Need union
--suppress=misra-c2012-19.2:*/application/bsp/bsp.h

# Use ThreadX MISRA mode (sets TX_DISABLE_INLINE) so tx_port.h parses without __GNUC__
-D__GNUC__
-DTX_MISRA_ENABLE
# Include ThreadX user config for proper macro expansion
--include=${CMAKE_SOURCE_DIR}/application/inc/tx_user.h
--project=${CPPCHECK_COMPDB}
--checkers-report=${CMAKE_BINARY_DIR}/${CPPCHECK_REPORT_FILENAME_NOEXT}_checker_report.txt
--inconclusive
)
# Generate a portable misra.json in the build directory
configure_file(
    "${CMAKE_SOURCE_DIR}/config/misra.json.in"
    "${CMAKE_BINARY_DIR}/misra.json"
    @ONLY
)

# Add MISRA addon if enabled
if(CPPCHECK_USE_ADDONS)
    message(STATUS "Cppcheck: MISRA addon ENABLED using ${CMAKE_BINARY_DIR}/misra.json")
    list(APPEND CPPCHECK_CLI_ARGS
        --addon=${CMAKE_BINARY_DIR}/misra.json
    )
else()
    message(STATUS "Cppcheck: MISRA addon DISABLED")
endif()

if(CMAKE_BUILD_TYPE STREQUAL "Release")
    list(APPEND CPPCHECK_CLI_ARGS
        --xml
        --output-file=${CMAKE_BINARY_DIR}/${CPPCHECK_REPORT_FILENAME_NOEXT}.xml
    )
else()
    list(APPEND CPPCHECK_CLI_ARGS
        --output-file=${CMAKE_BINARY_DIR}/${CPPCHECK_REPORT_FILENAME_NOEXT}.txt
    )
endif()
