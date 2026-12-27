/**
 * @file data_pool_config.h
 * @brief Target capability flags and compiler-portable hooks for Data Pool.
 */

#ifndef DATA_POOL_CONFIG_H
#define DATA_POOL_CONFIG_H

/** Set to 1 if the target MCU provides hardware ECC RAM for HW_ECC items. */
#ifndef DATA_POOL_TARGET_HAS_HW_ECC_RAM
#define DATA_POOL_TARGET_HAS_HW_ECC_RAM (0)
#endif

/** Set to 1 if the NVM/Flash backend already provides hardware ECC. */
#ifndef DATA_POOL_NVM_HAS_HW_ECC
#define DATA_POOL_NVM_HAS_HW_ECC (0)
#endif

/** Maximum byte size of any single Data Item payload (for static buffers). */
#ifndef DATA_POOL_MAX_ITEM_SIZE
#define DATA_POOL_MAX_ITEM_SIZE (64U)
#endif

/** Linker section attribute for items placed in hardware ECC RAM. */
#ifndef DATA_POOL_HW_ECC_SECTION
#if defined(__GNUC__) || defined(__clang__)
#define DATA_POOL_HW_ECC_SECTION \
    __attribute__((section(".data_pool_hw_ecc"), aligned(4)))
#else
/* clang-format off */
#error "data_pool requires a GNU-compatible compiler (__GNUC__ or __clang__) for __attribute__((section))"
/* clang-format on */
#endif
#endif

/** Compiler-portable weak linkage attribute for platform hooks. */
#ifndef DATA_POOL_WEAK
#if defined(__GNUC__) || defined(__clang__)
#define DATA_POOL_WEAK __attribute__((weak))
#else
/* clang-format off */
#error "data_pool requires a GNU-compatible compiler (__GNUC__ or __clang__) for __attribute__((weak))"
/* clang-format on */
#endif
#endif

#endif /* DATA_POOL_CONFIG_H */
