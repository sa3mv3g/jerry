cmake_minimum_required(VERSION 3.22)

project(data_pool C)

find_package(Python3 COMPONENTS Interpreter REQUIRED)

set(DATA_POOL_MANIFEST "${CMAKE_SOURCE_DIR}/config/data_pool_manifest.json")
set(DATA_POOL_CODEGEN_SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/codegen/data_pool_gen.py")
set(DATA_POOL_TEMPLATES_DIR "${CMAKE_CURRENT_SOURCE_DIR}/codegen/templates")
set(DATA_POOL_SCHEMA "${CMAKE_CURRENT_SOURCE_DIR}/codegen/schema/data_pool_manifest.schema.json")
set(DATA_POOL_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")

file(GLOB DATA_POOL_TEMPLATES "${DATA_POOL_TEMPLATES_DIR}/*.j2")
file(MAKE_DIRECTORY "${DATA_POOL_GENERATED_DIR}")

set(DATA_POOL_GEN_FILES
    "${DATA_POOL_GENERATED_DIR}/data_pool_items.h"
    "${DATA_POOL_GENERATED_DIR}/data_pool_helpers.h"
    "${DATA_POOL_GENERATED_DIR}/data_pool_items.c"
)

add_custom_command(
    OUTPUT ${DATA_POOL_GEN_FILES}
    COMMAND ${Python3_EXECUTABLE} "${DATA_POOL_CODEGEN_SCRIPT}"
            --config "${DATA_POOL_MANIFEST}"
            --output-dir "${DATA_POOL_GENERATED_DIR}"
            --template-dir "${DATA_POOL_TEMPLATES_DIR}"
    DEPENDS
        "${DATA_POOL_MANIFEST}"
        "${DATA_POOL_CODEGEN_SCRIPT}"
        "${DATA_POOL_SCHEMA}"
        ${DATA_POOL_TEMPLATES}
    COMMENT "Generating Data Pool headers and descriptors"
    VERBATIM
)

add_custom_target(generate_data_pool_items
    DEPENDS ${DATA_POOL_GEN_FILES}
)

add_library(data_pool STATIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src/data_pool.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/data_pool_ecc.c"
    "${DATA_POOL_GENERATED_DIR}/data_pool_items.c"
    "${DATA_POOL_GENERATED_DIR}/data_pool_items.h"
    "${DATA_POOL_GENERATED_DIR}/data_pool_helpers.h"
)

add_dependencies(data_pool generate_data_pool_items)

target_include_directories(data_pool
    PUBLIC
        "${DATA_POOL_GENERATED_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/inc"
)

target_compile_options(data_pool
    PRIVATE
        -Wall
        -Wextra
        -Werror
        -Wpedantic
        -Wconversion
        -Wsign-conversion
)
