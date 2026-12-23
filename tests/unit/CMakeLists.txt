# =============================================================================
# Modbus Library Unit Tests CMakeLists.txt
# =============================================================================
# Unity-based unit tests for the custom Modbus library
#
# Copyright (c) 2026
# =============================================================================

cmake_minimum_required(VERSION 3.22)
project(modbus_tests C)

# -----------------------------------------------------------------------------
# Unity Test Framework
# -----------------------------------------------------------------------------
# Unity is fetched from GitHub if not already available
include(FetchContent)

# Disable Unity config file requirement before fetching
set(UNITY_EXTENSION_FIXTURE OFF CACHE BOOL "" FORCE)
set(UNITY_EXTENSION_MEMORY OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
    unity
    GIT_REPOSITORY https://github.com/ThrowTheSwitch/Unity.git
    GIT_TAG        v2.6.0
)

# Set compile definition for Unity before making it available
add_compile_definitions(UNITY_INCLUDE_CONFIG_H=0)

FetchContent_MakeAvailable(unity)

# Copy unity_config.h to the Unity source directory so it can be found
file(COPY ${CMAKE_CURRENT_SOURCE_DIR}/unity_config.h
     DESTINATION ${unity_SOURCE_DIR}/src)

# -----------------------------------------------------------------------------
# Test Sources
# -----------------------------------------------------------------------------
set(TEST_SOURCES
    test_runner.c
    test_modbus_crc.c
    test_modbus_lrc.c
    test_modbus_pdu.c
    test_modbus_rtu.c
    test_modbus_ascii.c
    test_modbus_tcp.c
    test_modbus_callbacks.c
)

# -----------------------------------------------------------------------------
# Modbus Library Sources (for host compilation)
# -----------------------------------------------------------------------------
set(MODBUS_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/../../application/dependencies/modbus/src/util/modbus_crc.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../application/dependencies/modbus/src/util/modbus_lrc.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../application/dependencies/modbus/src/core/modbus_pdu.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../application/dependencies/modbus/src/protocol/modbus_rtu.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../application/dependencies/modbus/src/protocol/modbus_ascii.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../application/dependencies/modbus/src/protocol/modbus_tcp.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../application/dependencies/modbus/src/core/modbus_core.c
)

# -----------------------------------------------------------------------------
# Test Executable
# -----------------------------------------------------------------------------
add_executable(modbus_tests
    ${TEST_SOURCES}
    ${MODBUS_SOURCES}
)

target_include_directories(modbus_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../../application/dependencies/modbus/inc
    ${unity_SOURCE_DIR}/src
)

target_link_libraries(modbus_tests PRIVATE
    unity
)

# Enable all warnings
target_compile_options(modbus_tests PRIVATE
    $<$<C_COMPILER_ID:GNU>:-Wall -Wextra -Wpedantic>
    $<$<C_COMPILER_ID:Clang>:-Wall -Wextra -Wpedantic>
    $<$<C_COMPILER_ID:MSVC>:/W4>
)

# Define test configuration
target_compile_definitions(modbus_tests PRIVATE
    MODBUS_ENABLE_RTU=1
    MODBUS_ENABLE_ASCII=1
    MODBUS_ENABLE_TCP=1
    UNITY_INCLUDE_CONFIG_H=0
)

# -----------------------------------------------------------------------------
# Data Pool Unit Tests
# -----------------------------------------------------------------------------
get_filename_component(REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(DATA_POOL_DIR "${REPO_ROOT}/application/dependencies/data_pool")
set(DATA_POOL_MANIFEST "${REPO_ROOT}/config/data_pool_manifest.json")
set(DATA_POOL_CODEGEN_SCRIPT "${DATA_POOL_DIR}/codegen/data_pool_gen.py")
set(DATA_POOL_TEMPLATES_DIR "${DATA_POOL_DIR}/codegen/templates")
set(DATA_POOL_SCHEMA "${DATA_POOL_DIR}/codegen/schema/data_pool_manifest.schema.json")
set(DATA_POOL_GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/data_pool_generated")

file(GLOB DATA_POOL_TEMPLATES "${DATA_POOL_TEMPLATES_DIR}/*.j2")
file(MAKE_DIRECTORY "${DATA_POOL_GEN_DIR}")

set(DATA_POOL_GEN_FILES
    "${DATA_POOL_GEN_DIR}/data_pool_items.h"
    "${DATA_POOL_GEN_DIR}/data_pool_helpers.h"
    "${DATA_POOL_GEN_DIR}/data_pool_items.c"
)

find_program(UV_EXECUTABLE uv)
if(UV_EXECUTABLE)
    set(DATA_POOL_PYTHON_CMD "${UV_EXECUTABLE}" run python)
else()
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    set(DATA_POOL_PYTHON_CMD "${Python3_EXECUTABLE}")
endif()

add_custom_command(
    OUTPUT ${DATA_POOL_GEN_FILES}
    COMMAND ${DATA_POOL_PYTHON_CMD} "${DATA_POOL_CODEGEN_SCRIPT}"
            --config "${DATA_POOL_MANIFEST}"
            --output-dir "${DATA_POOL_GEN_DIR}"
            --template-dir "${DATA_POOL_TEMPLATES_DIR}"
    WORKING_DIRECTORY "${REPO_ROOT}"
    DEPENDS
        "${DATA_POOL_MANIFEST}"
        "${DATA_POOL_CODEGEN_SCRIPT}"
        "${DATA_POOL_SCHEMA}"
        ${DATA_POOL_TEMPLATES}
    COMMENT "Generating Data Pool files for unit tests..."
    VERBATIM
)

add_custom_target(generate_data_pool_test_items
    DEPENDS ${DATA_POOL_GEN_FILES}
)

set(DATA_POOL_TEST_SOURCES
    test_data_pool_runner.c
    test_data_pool_mocks.c
    test_data_pool_ecc.c
    test_data_pool.c
)

set(DATA_POOL_SOURCES
    "${DATA_POOL_DIR}/src/data_pool.c"
    "${DATA_POOL_DIR}/src/data_pool_ecc.c"
    "${DATA_POOL_GEN_DIR}/data_pool_items.c"
)

add_executable(data_pool_tests
    ${DATA_POOL_TEST_SOURCES}
    ${DATA_POOL_SOURCES}
)

add_dependencies(data_pool_tests generate_data_pool_test_items)

target_include_directories(data_pool_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    "${DATA_POOL_GEN_DIR}"
    "${DATA_POOL_DIR}/inc"
    ${unity_SOURCE_DIR}/src
)

target_link_libraries(data_pool_tests PRIVATE
    unity
    $<$<NOT:$<C_COMPILER_ID:MSVC>>:m>
)

target_compile_options(data_pool_tests PRIVATE
    $<$<C_COMPILER_ID:GNU>:-Wall -Wextra -Wpedantic -Werror>
    $<$<C_COMPILER_ID:Clang>:-Wall -Wextra -Wpedantic -Werror>
    $<$<C_COMPILER_ID:MSVC>:/W4 /WX>
)

target_compile_definitions(data_pool_tests PRIVATE
    UNITY_INCLUDE_CONFIG_H=0
)

# -----------------------------------------------------------------------------
# CTest Integration
# -----------------------------------------------------------------------------
enable_testing()
add_test(NAME modbus_unit_tests COMMAND modbus_tests)
add_test(NAME data_pool_unit_tests COMMAND data_pool_tests)

# -----------------------------------------------------------------------------
# Custom Targets for Running Tests
# -----------------------------------------------------------------------------
add_custom_target(run_modbus_tests
    COMMAND modbus_tests
    DEPENDS modbus_tests
    WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
    COMMENT "Running Modbus unit tests..."
)

add_custom_target(run_data_pool_tests
    COMMAND data_pool_tests
    DEPENDS data_pool_tests
    WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
    COMMENT "Running Data Pool unit tests..."
)
