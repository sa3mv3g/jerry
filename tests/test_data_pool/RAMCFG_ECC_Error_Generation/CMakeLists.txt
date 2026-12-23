cmake_minimum_required(VERSION 3.22)

#
# This file is generated only once,
# and is not re-generated if converter is called multiple times.
#
# User is free to modify the file as much as necessary
#

# Setup compiler settings
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)


# Define the build type
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Debug")
endif()

# Set the project name
set(CMAKE_PROJECT_NAME RAMCFG_ECC_Error_Generation)

# Enable compile command to ease indexing with e.g. clangd
set(CMAKE_EXPORT_COMPILE_COMMANDS TRUE)

# Core project settings
project(${CMAKE_PROJECT_NAME})
message("Build type: " ${CMAKE_BUILD_TYPE})

# Enable CMake support for ASM and C languages
enable_language(C ASM)

# Create an executable object type
add_executable(${CMAKE_PROJECT_NAME})

# Add STM32CubeMX generated sources
add_subdirectory(cmake/stm32cubemx)

# -----------------------------------------------------------------------------
# Data Pool Module (compiled with hardware ECC RAM enabled on SRAM3)
# -----------------------------------------------------------------------------
get_filename_component(JERRY_REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)
set(DATA_POOL_DIR "${JERRY_REPO_ROOT}/application/dependencies/data_pool")
set(DATA_POOL_MANIFEST "${JERRY_REPO_ROOT}/config/data_pool_manifest.json")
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
    WORKING_DIRECTORY "${JERRY_REPO_ROOT}"
    DEPENDS
        "${DATA_POOL_MANIFEST}"
        "${DATA_POOL_CODEGEN_SCRIPT}"
        "${DATA_POOL_SCHEMA}"
        ${DATA_POOL_TEMPLATES}
    COMMENT "Generating Data Pool files for RAMCFG HW ECC test..."
    VERBATIM
)

add_custom_target(generate_data_pool_hw_ecc_items
    DEPENDS ${DATA_POOL_GEN_FILES}
)

add_dependencies(${CMAKE_PROJECT_NAME} generate_data_pool_hw_ecc_items)

# Link directories setup
target_link_directories(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined library search paths
)

# Add sources to executable
target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    "${DATA_POOL_DIR}/src/data_pool.c"
    "${DATA_POOL_DIR}/src/data_pool_ecc.c"
    "${DATA_POOL_GEN_DIR}/data_pool_items.c"
)

# Add include paths
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
    "${DATA_POOL_GEN_DIR}"
    "${DATA_POOL_DIR}/inc"
)

# Add project symbols (macros)
target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE
    DATA_POOL_TARGET_HAS_HW_ECC_RAM=1
)

# Remove wrong libob.a library dependency when using cpp files
list(REMOVE_ITEM CMAKE_C_IMPLICIT_LINK_LIBRARIES ob)

# Add linked libraries
target_link_libraries(${CMAKE_PROJECT_NAME}
    stm32cubemx

    # Add user defined libraries
)
