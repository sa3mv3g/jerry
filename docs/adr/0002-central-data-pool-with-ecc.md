# ADR 0002: Central Data Pool with SECDED and Hardware ECC Hooks

**Status:** Accepted
**Date:** 2026-12-19

We are moving ownership of all shared application data (I/O, measurements, setpoints, calibration, configuration, and diagnostics) out of generated Modbus register structs into a central, protocol-agnostic static C library (`application/dependencies/data_pool/`) driven by a compile-time JSON manifest. Protocol layers (Modbus TCP now; Modbus RTU, CAN-FD, and USB later) will become thin adapters with no duplicate storage, eliminating cross-protocol coherence bugs.

Critical Data Items are protected by per-item Protection Classes (`NONE`, `SW_ECC`, `HW_ECC`) using **Hamming(8,4) SECDED** in software, with a compiler-portable linker section hook for Hardware ECC RAM (automatically falling back to `SW_ECC` on MCUs without Hardware ECC RAM), a compile-time flag to toggle Software ECC on Flash/NVM, and an ISR-safe address-mapping hook for hardware ECC interrupts. Persistent items use RAM-first writes with explicit `Save()` commits and fail-closed `CORRUPT` flagging on uncorrectable NVM errors at boot.

## Considered Options

- **Modbus structs + per-protocol syncing:** Rejected because adding Modbus RTU / CAN-FD creates duplicate state, race conditions, and no unified ECC story.
- **Hamming(7,4) from legacy `nvm_store.c`:** Rejected because pure Hamming(7,4) cannot detect 2-bit errors (the legacy uncorrectable branch was unreachable dead code) and silently miscorrects double-bit flips.
- **Hamming(39,32) word-level SECDED:** Lower memory overhead (25% vs. 100%), but rejected in favor of Hamming(8,4) SECDED for zero-padding support across arbitrary byte sizes and stronger per-nibble fault tolerance.
- **Write-through persistence & silent default fallback on corrupt NVM:** Rejected because write-through causes Flash wear and stalls real-time callers, and silently loading uncalibrated defaults after Flash corruption is unsafe for an industrial controller.

## Consequences

- **Positive:** Single source of truth across all protocols; portable across MCU vendors with or without hardware ECC; single-bit RAM errors auto-scrub transparently while uncorrectable errors fail closed without overwriting caller buffers.
- **Negative:** `SW_ECC` items consume 2× RAM (and 2× NVM when `DATA_POOL_NVM_HAS_HW_ECC=0`); existing Modbus callbacks ([`application/src/modbus_device_callbacks.c`](application/src/modbus_device_callbacks.c)), monitor task ([`application/src/monitor_task.c`](application/src/monitor_task.c)), and BSP ([`application/bsp/stm/bsp.c`](application/bsp/stm/bsp.c)) will need to be migrated off direct `jerry_device_*` register struct access.
