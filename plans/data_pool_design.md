# Data Pool (`data_pool`) Design

## 1. Purpose & Scope

`data_pool` is a statically allocated, thread-safe C library in [`application/dependencies/data_pool/`](application/dependencies/data_pool) that acts as the **single source of truth** for all shared application data: digital I/O, measurements, setpoints, calibration, configuration, and diagnostics.

Communication protocols (Modbus TCP today; Modbus RTU, CAN-FD, and USB in the future) do **not** keep their own copies of values. Each protocol acts as a thin adapter that maps protocol addresses to `data_pool` **Data Item** IDs. This eliminates cross-protocol coherence bugs and gives critical data uniform ECC protection and NVM persistence.

### What `data_pool` Owns vs. Leaves Out

| Owned by `data_pool` | Left to Application / Protocol Adapters |
| :--- | :--- |
| Static RAM storage for all Data Items | Protocol-level read-only vs. read/write permissions |
| Software ECC (Hamming(8,4) SECDED) & HW ECC hooks | Hardware actuator side effects (PWM, I2C DO, RTC) |
| Optional compile-time min/max bounds & float `NaN`/`Inf` checks | RTOS mutex implementation & NVM/Flash driver (injected via hooks) |
| Explicit RAM-to-NVM save, boot load, and health tracking | Fault policy (entering safe state, logging, recalibration) |

---

## 2. Architecture Overview

```mermaid
flowchart TB
    subgraph Protocols_and_Tasks
        MTCP[Modbus TCP Adapter]
        MRTU[Future: Modbus RTU / CAN-FD]
        MON[Monitor & Control Tasks]
    end

    subgraph Data_Pool_Library
        API[DataPool Public API]
        VAL[Bounds & NaN Validation]
        ECC[SW ECC Engine - Hamming 8-4 SECDED]
        DESC[Generated const Descriptor Table in Flash]
        STATE[Volatile Item Health & Dirty Flags]
        HWHOOK[ISR-Safe HW ECC Hook]
    end

    subgraph Static_RAM_Buffers
        R_PLAIN[Standard RAM - Protection NONE]
        R_SW[Standard RAM - Protection SW_ECC 2x bytes]
        R_HW[HW ECC RAM Section - Protection HW_ECC]
    end

    subgraph Platform_Ports
        LOCK[OS Mutex Hooks - ThreadX]
        NVM[NVM Read/Write Hooks - Flash/EEPROM]
        ISR[MCU ECC Interrupt - RAMCFG / FLASH]
    end

    MTCP --> API
    MRTU --> API
    MON --> API
    API --> VAL
    API --> LOCK
    API --> DESC
    API --> STATE
    API --> ECC
    API --> R_PLAIN
    ECC --> R_SW
    API --> R_HW
    API --> NVM
    ISR --> HWHOOK
    HWHOOK --> DESC
    HWHOOK --> STATE
```

---

## 3. Compile-Time Definition (Manifest & Codegen)

All Data Items are defined at compile time in a JSON **Data Pool Manifest** validated against a JSON Schema. A Python code generator bundled with `data_pool` (following the pattern of [`tools/modbus_codegen/`](tools/modbus_codegen)) generates C source/header files at build time:

- **Item ID enum:** `DATA_POOL_ID_<NAME>`
- **Immutable descriptor table (`const` in Flash):** ID, payload size, type tag, pointer to RAM slot, pointer to compile-time default, optional min/max bounds, Protection Class, persistence flag, and NVM key.
- **Static backing buffers:** Pre-sized at compile time with zero dynamic allocation (`SW_ECC` slots allocate `2 * size_bytes`; `HW_ECC` slots carry the linker section attribute).
- **Typed wrappers:** Thin inline getters/setters (`DataPool_Get_<Item>`, `DataPool_Set_<Item>`) for compile-time type safety over the generic byte-buffer API.

### Minimal Manifest Example

```json
{
  "items": [
    {
      "name": "adc_0_raw",
      "type": "uint16",
      "default": 0,
      "protection": "NONE",
      "persistent": false
    },
    {
      "name": "adc_0_scale_factor",
      "type": "float32",
      "default": 1.0,
      "min": 0.01,
      "max": 100.0,
      "protection": "HW_ECC",
      "persistent": true,
      "nvm_key": 104
    }
  ]
}
```

Supported payload types: `bool`, `uint8`/`int8`, `uint16`/`int16`, `uint32`/`int32`, `float32`, and fixed-size byte arrays/structs.

---

## 4. Protection Classes & ECC Design

Each Data Item selects one **Protection Class** in the manifest:

| Protection Class | Target with HW ECC RAM (`DATA_POOL_TARGET_HAS_HW_ECC_RAM=1`) | Target without HW ECC RAM (`=0`) |
| :--- | :--- | :--- |
| `NONE` | Plain standard RAM | Plain standard RAM |
| `SW_ECC` | Standard RAM, encoded with Hamming(8,4) SECDED | Standard RAM, encoded with Hamming(8,4) SECDED |
| `HW_ECC` | Placed in HW ECC RAM via linker section hook (no SW overhead) | **Automatic fallback** to `SW_ECC` |

### 4.1 Software ECC: Hamming(8,4) SECDED

- Each byte is split into two 4-bit nibbles; each nibble is stored as an 8-bit **extended Hamming(8,4) SECDED** codeword (7 Hamming bits + 1 overall parity bit).
- Guarantees **1-bit error correction** and **2-bit error detection** per nibble, fixing the silent 2-bit miscorrection bug present in the legacy Hamming(7,4) reference implementation.
- Implemented from scratch in MISRA C:2012-compliant C (no caller-supplied scratch buffer required; encodes/decodes byte-by-byte).

### 4.2 Linker Section Hook (Hardware ECC RAM)

A compiler-portable macro in `data_pool_config.h` lets the BSP/linker script place `HW_ECC` backing buffers into hardware ECC memory (e.g., STM32H563 SRAM2/SRAM3/BKPRAM):

```c
#ifndef DATA_POOL_HW_ECC_SECTION
#define DATA_POOL_HW_ECC_SECTION __attribute__((section(".data_pool_hw_ecc")))
#endif
```

The target linker script (e.g., [`STM32H563xx_FLASH_ns.ld`](application/bsp/stm/stm32h563/NonSecure/STM32H563xx_FLASH_ns.ld)) maps `.data_pool_hw_ecc` into the ECC-enabled SRAM region. For other compilers (Clang, IAR, etc.), the macro is overridden in the target toolchain/config header.

### 4.3 Flash / NVM ECC Handling

A compile-time target flag controls whether `data_pool` wraps NVM payloads in Software ECC:

- `DATA_POOL_NVM_HAS_HW_ECC=1` (e.g., STM32H563 internal Flash, which has hardware SECDED): `data_pool` stores raw payload bytes via `nvm_write` / `nvm_read`.
- `DATA_POOL_NVM_HAS_HW_ECC=0` (e.g., non-ECC Flash or external I2C/SPI EEPROM): `data_pool` automatically encodes/decodes NVM payloads with Hamming(8,4) SECDED.

### 4.4 ECC Error Behavior & Auto-Scrubbing

| Error Event | Module Action | Caller Result |
| :--- | :--- | :--- |
| **1-bit SW ECC error (RAM read)** | Auto-scrub (rewrite repaired codeword back to RAM immediately), increment corrected counter, fire optional `on_fault` | Output buffer receives valid data; returns `DATA_POOL_OK_CORRECTED` |
| **1-bit ECC error (NVM boot load)** | Load repaired value to RAM, mark item `needs_nvm_scrub`, fire `on_fault` (no Flash erase inside boot/read) | Item usable in RAM; app can call `DataPool_Save()` to refresh NVM |
| **2-bit / uncorrectable error (SW or HW)** | Leave caller output buffer **untouched**, mark item `CORRUPT`, increment uncorrectable counter, fire `on_fault` | Returns `DATA_POOL_ERR_CORRUPT` |

Once an item is marked `CORRUPT`, all subsequent reads return `DATA_POOL_ERR_CORRUPT` until the application explicitly clears it via `DataPool_Write()`, `DataPool_ReloadFromNvm()`, or `DataPool_ResetToDefault()`.

---

## 5. Hardware ECC Interrupt Hook

Hardware ECC errors (e.g., STM32H563 `RAMCFG_IRQn`, `FLASH_IRQn`, or NMI) arrive in interrupt context where RTOS mutexes cannot be acquired. `data_pool` exposes one lock-free, ISR-safe entry point:

```c
DataPool_StatusType DataPool_ReportHwEccError(
    DataPool_CtxType *ctx,
    const DataPool_HwEccEventType *event);
```

`DataPool_HwEccEventType` carries:
- `source`: `DATA_POOL_MEM_RAM` or `DATA_POOL_MEM_NVM`
- `severity`: `DATA_POOL_ECC_SINGLE_BIT` or `DATA_POOL_ECC_DOUBLE_BIT`
- `fault_addr`: `uintptr_t` faulting address (if captured by hardware)
- `has_addr`: `bool` (`false` if the chip's ECC controller does not latch an exact address)

**ISR Resolution Flow:**
1. Scans the read-only `const` Descriptor Table in Flash (no lock needed).
2. If `has_addr == true` and `fault_addr` does not fall within any Data Pool item's memory range, returns `DATA_POOL_ERR_NOT_IN_POOL`.
3. If a matching item is found: updates atomic/volatile ECC counters; on `DOUBLE_BIT`, marks that item `CORRUPT`.
4. If `has_addr == false` on `DOUBLE_BIT`: **fail-safe** — marks all `HW_ECC` items in the affected memory source `CORRUPT`.
5. Optionally invokes an ISR-safe `on_fault` hook so the app can signal a monitoring task (e.g., via a ThreadX event flag).

### 5.1 On-Silicon Fault Injection (NUCLEO-H563ZI / STM32H563 SRAM3)

To deliberately corrupt a `HW_ECC` item living in SRAM3 on target:

```c
HAL_RAMCFG_StopECC(&hramcfg_SRAM3);  /* stop ECC so parity bits are not updated */
*word_ptr = corrupted_word;           /* write raw corrupted 32-bit word         */
__DSB();
HAL_RAMCFG_StartECC(&hramcfg_SRAM3);  /* restart ECC; the next read trips the ISR */
```

- 1-bit flip (`orig ^ 0x1`): hardware auto-corrects on read → SE callback + SEAR; [`DataPool_ReportHwEccError`](application/dependencies/data_pool/inc/data_pool.h) records it, the read still returns `DATA_POOL_OK`, item stays `DATA_POOL_HEALTH_OK`.
- 2-bit flip (`orig ^ 0x3`): DE callback + DEAR → item marked `DATA_POOL_HEALTH_CORRUPT`; reads fail closed with `DATA_POOL_ERR_CORRUPT` (caller buffer untouched; Modbus surfaces exception 0x08). Recover via `DataPool_ResetToDefault()` or `DataPool_Write()`.
- SEAR/DEAR latch the 32-bit **word offset** within SRAM3; convert to the non-secure address as `SRAM3_BASE_NS + (offset << 2)` (fall back to a byte offset if the pool answers `DATA_POOL_ERR_NOT_IN_POOL`).

---

## 6. Persistence Lifecycle (RAM ↔ NVM)

- **Boot (`DataPool_Init`):**
  - Non-persistent items load their compile-time defaults into RAM.
  - Persistent items are read via `port->nvm_read`:
    - **Valid:** Loaded into RAM (`DATA_POOL_HEALTH_OK`).
    - **Not found (blank/factory Flash):** Compile-time default loaded into RAM (`DATA_POOL_HEALTH_DEFAULT`).
    - **Corrupt (uncorrectable ECC or read error):** Fail-closed — item is marked `DATA_POOL_HEALTH_CORRUPT` so the application explicitly decides whether to reset to default or enter a safe fault state.
- **Runtime Write (`DataPool_Write`):** Updates RAM only (fast, no Flash wear) and sets the item's `dirty` flag if persistent.
- **Explicit Commit (`DataPool_Save` / `DataPool_SaveAllDirty`):**
  1. Acquires the pool lock, reads/validates the item into a small local buffer (and SW-ECC-encodes if `DATA_POOL_NVM_HAS_HW_ECC == 0`), then **releases the pool lock**.
  2. Calls `port->nvm_write` outside the RAM lock so real-time readers are never stalled by Flash program/erase latency.
  3. Clears the `dirty` flag only if the NVM write succeeds. Skips clean items in `SaveAllDirty` to minimize Flash wear.

---

## 7. Concurrency, Portability & Public API

`data_pool` has **no direct dependency on ThreadX or STM32 HAL**. Platform primitives are injected once at `DataPool_Init()` through `DataPool_PortType`:
- `lock()` / `unlock()` — wired to a static ThreadX mutex in Jerry (no-op/mock in Unity host tests).
- `nvm_read(key, buf, len)` / `nvm_write(key, buf, len)` — wired to the BSP NVM/EEPROM driver in Jerry (RAM mock in Unity tests).
- `on_fault(event)` — optional fault/ECC notification callback.

**Context rules:** All normal API functions (`Init`, `Read`, `Write`, `Save`, `Reload`, `ResetToDefault`) are called from **thread context only**. Only `DataPool_ReportHwEccError()` is ISR-safe.

### API Naming & Core Surface

Conventions: `DataPool_<Verb>()` functions, `DataPool_<Name>Type` types, `DATA_POOL_<NAME>` enums/macros, explicit static `DataPool_CtxType *ctx` handle (no hidden singletons).

```c
/* Lifecycle */
DataPool_StatusType DataPool_Init(DataPool_CtxType *ctx,
                                  const DataPool_ConfigType *cfg,
                                  const DataPool_PortType *port);

/* Core Read / Write (thread context) */
DataPool_StatusType DataPool_Read(DataPool_CtxType *ctx,
                                  DataPool_IdType id,
                                  void *out_buf,
                                  size_t buf_size);

DataPool_StatusType DataPool_Write(DataPool_CtxType *ctx,
                                   DataPool_IdType id,
                                   const void *in_buf,
                                   size_t buf_size);

/* Explicit Persistence & Recovery (thread context) */
DataPool_StatusType DataPool_Save(DataPool_CtxType *ctx, DataPool_IdType id);
DataPool_StatusType DataPool_SaveAllDirty(DataPool_CtxType *ctx);
DataPool_StatusType DataPool_ReloadFromNvm(DataPool_CtxType *ctx, DataPool_IdType id);
DataPool_StatusType DataPool_ResetToDefault(DataPool_CtxType *ctx, DataPool_IdType id);

/* Health & Diagnostics */
DataPool_StatusType DataPool_GetHealth(DataPool_CtxType *ctx,
                                       DataPool_IdType id,
                                       DataPool_HealthType *out_health);
DataPool_StatusType DataPool_GetStats(DataPool_CtxType *ctx,
                                      DataPool_StatsType *out_stats);

/* Hardware ECC Hook (ISR-safe, lock-free) */
DataPool_StatusType DataPool_ReportHwEccError(DataPool_CtxType *ctx,
                                              const DataPool_HwEccEventType *event);
```

### Status Codes

| Status | Meaning |
| :--- | :--- |
| `DATA_POOL_OK` | Operation succeeded with no errors |
| `DATA_POOL_OK_CORRECTED` | Read succeeded; 1-bit SW ECC error corrected and scrubbed |
| `DATA_POOL_ERR_INVALID_ARG` | NULL pointer, unknown ID, or size mismatch |
| `DATA_POOL_ERR_NOT_INIT` | Pool context has not been initialized |
| `DATA_POOL_ERR_OUT_OF_RANGE` | Write rejected by min/max bounds or float `NaN`/`Inf` check |
| `DATA_POOL_ERR_CORRUPT` | Uncorrectable ECC error; output buffer untouched |
| `DATA_POOL_ERR_LOCK_FAILED` | OS lock acquisition failed |
| `DATA_POOL_ERR_NVM_IO` | Underlying NVM backend read/write error |
| `DATA_POOL_ERR_NOT_PERSISTENT` | `Save`/`Reload` called on a non-persistent item |
| `DATA_POOL_ERR_NOT_IN_POOL` | Reported HW ECC address is outside Data Pool memory |

---

## 8. Folder Structure & Project Compliance

```text
application/dependencies/data_pool/
├── CMakeLists.txt
├── inc/
│   ├── data_pool.h            # Main public API
│   ├── data_pool_types.h      # Status codes, descriptors, port & event structs
│   └── data_pool_config.h     # Target capability & linker section hook macros
├── src/
│   ├── data_pool.c            # Core pool engine, locking, NVM orchestration, HW hook
│   └── data_pool_ecc.c        # Hamming(8,4) SECDED encoder/decoder
└── codegen/
    ├── data_pool_codegen.py   # Manifest validator & C code generator
    ├── schema/
    │   └── data_pool_manifest.schema.json
    └── templates/
        ├── data_pool_items.h.j2
        └── data_pool_items.c.j2
```

**Compliance checklist:**
- Pure C + Python codegen (`uv`-managed, Ruff + Pylint compliant).
- Zero dynamic memory allocation; all buffers statically sized by codegen.
- Strict compiler flags (`-Wall -Wextra -Werror -Wconversion`), `clang-format` (Google style), `cppcheck` MISRA C:2012 + CERT-C, and Lizard HIS metrics.
- Full host unit test suite in [`tests/unit/`](tests/unit) (Unity) covering Hamming(8,4) 0/1/2-bit injection, auto-scrubbing, fail-closed boot corruption, HW ECC address mapping, bounds validation, and mock NVM persistence.
