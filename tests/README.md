# Modbus Library Tests

This directory contains comprehensive tests for the custom Modbus library
and the Central Data Pool module.

## Test Structure

```
tests/
├── unit/                          # Unity-based C unit tests (host build)
│   ├── CMakeLists.txt             # Build config (modbus_tests, data_pool_tests,
│   │                              #  data_pool_tests_hw_ecc executables)
│   ├── unity_config.h             # Unity configuration
│   ├── test_runner.c              # Modbus unit test runner (RUN_TEST list)
│   ├── test_modbus_crc.c          # CRC-16 known-answer vector tests
│   ├── test_modbus_lrc.c          # LRC + ASCII conversion tests
│   ├── test_modbus_pdu.c          # PDU encode/decode tests
│   ├── test_modbus_rtu.c          # RTU framing tests
│   ├── test_modbus_ascii.c        # ASCII framing tests
│   ├── test_modbus_tcp.c          # TCP/MBAP framing tests
│   ├── test_modbus_callbacks.c    # Stub callbacks for core tests
│   ├── test_modbus_core.c         # Core FC dispatch + quantity validation tests
│   ├── test_data_pool_runner.c    # Data Pool test runner
│   ├── test_data_pool.c           # Data Pool usage + negative tests
│   ├── test_data_pool_ecc.c       # Hamming(8,4) SECDED ECC tests
│   ├── test_data_pool_mocks.c/.h  # NVM / lock / fault-injection mocks
├── unit_python/
│   └── test_modbus_codegen.py     # pytest tests for tools/modbus_codegen
├── integration/                   # Python pymodbus integration tests (need HW)
│   ├── conftest.py                # Pytest fixtures + collect_ignore for scripts
│   ├── raw_client.py              # Raw socket Modbus client helper
│   ├── register_map.py            # Register map constants
│   ├── test_config.py             # Test configuration (host/port/unit)
│   ├── test_coils.py              # Coil tests (FC01, FC05, FC15)
│   ├── test_discrete_inputs.py    # Discrete input tests (FC02)
│   ├── test_holding_registers.py  # Register tests (FC03, FC06, FC16)
│   ├── test_input_registers.py    # Input register tests (FC04)
│   ├── test_calibration_save.py   # Calibration persistence tests
│   ├── test_modbus_connection.py  # Connection / session script (run manually)
│   ├── test_modbus_performance.py # Performance script (run manually, --quick)
│   ├── test_modbus_robustness.py  # Robustness / malformed-frame tests
│   └── test_modbus_tcp_manual.py  # Manual TCP debug script (run manually)
├── test_data_pool/                # STM32CubeMX HW ECC reference project
│   └── RAMCFG_ECC_Error_Generation/
└── README.md                      # This file
```

## Unit Tests (Unity Framework, C)

### Prerequisites

- CMake >= 3.22
- C compiler (GCC, Clang, or MSVC)
- Unity test framework (automatically fetched by CMake via FetchContent)
- `uv` (for the data-pool codegen step) or Python >= 3.10

### Building Unit Tests

```bash
# From project root
cmake -S tests/unit -B build_tests
cmake --build build_tests
```

This produces three executables:

| Executable | Description |
|---|---|
| `build_tests/modbus_tests` | Modbus library unit tests (CRC/LRC/PDU/RTU/ASCII/TCP/Core) |
| `build_tests/data_pool_tests` | Data Pool unit tests (default SW-ECC build) |
| `build_tests/data_pool_tests_hw_ecc` | Data Pool unit tests compiled with `DATA_POOL_TARGET_HAS_HW_ECC_RAM=1` (HW ECC variant, matches on-target) |

### Running with CTest

```bash
ctest --test-dir build_tests --output-on-failure
```

Or run an individual executable:

```bash
./build_tests/modbus_tests
./build_tests/data_pool_tests
./build_tests/data_pool_tests_hw_ecc
```

### Test Coverage

| Module | Tests | Description |
|--------|-------|-------------|
| CRC-16 | 16 | CRC calc + verification, known-answer vectors (empty, 0x01, FC01/03/05/15/16 frames, "123456789", 256-byte pattern) |
| LRC | 19 | LRC calc + ASCII conversion, known-answer + edge cases |
| PDU | 18 | PDU encode/decode for all function codes + NULL/edge cases |
| RTU | 18 | RTU frame build/parse, timing, addressing, NULL cases |
| ASCII | 13 | ASCII frame build/parse, addressing, round-trip |
| TCP | 14 | TCP/MBAP frame handling, transaction IDs, round-trip |
| Core | 17 | FC dispatch (FC01/03/05/15/16), quantity validation (0 -> 0x03, >max -> 0x03), unsupported FC -> 0x01, init/deinit |
| Data Pool (SW ECC) | 33 | ECC SECDED, usage lifecycle, persistence, negative cases (1 ignored in HW-ECC build) |
| Data Pool (HW ECC) | 33 | Same suite with `DATA_POOL_TARGET_HAS_HW_ECC_RAM=1`; asserts `protection_class == DATA_POOL_PROT_HW_ECC` for `ADC0SCALINGFACTOR` (3 SW-only tests ignored) |

## Unit Tests (Python, pytest)

Tests for the Modbus register-map code generator
([`tools/modbus_codegen/modbus_codegen.py`](../tools/modbus_codegen/modbus_codegen.py)):

```bash
uv run python -m pytest tests/unit_python/ -q
```

Covers MAX_ADDR calculation (incl. multi-register uint32), preprocessing,
header-only generation, and pinning generated `#define ... <addr>U` values
to the real [`config/jerry_registers.json`](../config/jerry_registers.json)
(HR max 308, IR max 104, coils max 32, DI max 7).

Lint/format:

```bash
uv run ruff check tests/unit_python/
uv run ruff format --check tests/unit_python/
```

## Integration Tests (pymodbus, requires hardware)

### Prerequisites

- Python >= 3.10, `uv` (recommended)
- pymodbus, pytest (installed via `uv sync`)
- STM32 target device running the Modbus slave firmware

### Running Integration Tests

```bash
# All pytest-collected integration tests against a device
MODBUS_HOST=<ip> uv run python -m pytest tests/integration/ -v

# Specific file
MODBUS_HOST=<ip> uv run python -m pytest tests/integration/test_holding_registers.py -v
```

The script-style files (`test_modbus_connection.py`,
`test_modbus_performance.py`, `test_modbus_tcp_manual.py`) are
auto-ignored by [`conftest.py`](integration/conftest.py) during pytest
collection; run them directly:

```bash
# Performance benchmark (quick mode)
uv run python tests/integration/test_modbus_performance.py --host <ip> --quick

# Full performance run
uv run python tests/integration/test_modbus_performance.py --host <ip>

# Manual TCP debug
uv run python tests/integration/test_modbus_tcp_manual.py --host <ip>
```

Host/port/unit-id defaults live in
[`tests/integration/test_config.py`](integration/test_config.py); override
with the `MODBUS_HOST` environment variable.

### Test Categories

| Category | Marker | Description |
|----------|--------|-------------|
| Hardware | `@pytest.mark.hardware` | Requires physical device |
| Slow | `@pytest.mark.slow` | Long-running tests |
| Stress | `@pytest.mark.stress` | Stress/load tests |

## Test Plan

See [plans/modbus_library_test_plan.md](../plans/modbus_library_test_plan.md)
for the complete test plan including architecture, detailed test cases,
test data and vectors, pass/fail criteria, and coverage requirements.

## Adding New Tests

### C Unit Tests

1. Create a new test file `test_modbus_<module>.c` (or add to
   `test_data_pool.c` for the data pool).
2. Include Unity and the modbus/data-pool headers.
3. Implement test functions with `void test_<name>(void)` signature.
4. Add `extern` declarations and `RUN_TEST(test_<name>);` calls in the
   relevant runner (`test_runner.c` or `test_data_pool_runner.c`).
5. Add the file to `TEST_SOURCES` / `DATA_POOL_TEST_SOURCES` in
   [`tests/unit/CMakeLists.txt`](unit/CMakeLists.txt).

### Python Unit Tests

Add a test method to [`tests/unit_python/test_modbus_codegen.py`](unit_python/test_modbus_codegen.py).

### Integration Tests

1. Create a new file `tests/integration/test_<feature>.py`.
2. Use the fixtures from [`conftest.py`](integration/conftest.py).
3. Mark hardware-dependent tests with `@pytest.mark.hardware`.

## Troubleshooting

### Unit Tests

**Unity not found**: CMake fetches Unity via FetchContent; ensure internet
access on first configure.

**Compilation errors**: Check that the library headers are on the include
path (set in [`tests/unit/CMakeLists.txt`](unit/CMakeLists.txt)).

**Data-pool codegen fails**: Ensure `uv` (or Python 3) is available; the
CMake custom command runs `data_pool_gen.py` at build time.

### Python Unit Tests

**Import errors**: Run `uv sync` from the repo root first.

### Integration Tests

**Connection refused**: Verify the STM32 is running and `MODBUS_HOST` is
correct.

**Timeout errors**: Increase `TIMEOUT` in
[`test_config.py`](integration/test_config.py).

## Continuous Integration

Example GitHub Actions workflow:

```yaml
name: Tests

on: [push, pull_request]

jobs:
  unit-tests:
    runs-on: ubuntu-latest
    steps:
      - uses: actions/checkout@v4
      - uses: astral-sh/setup-uv@v4
      - name: Build C unit tests
        run: |
          cmake -S tests/unit -B build_tests
          cmake --build build_tests
      - name: Run C unit tests
        run: ctest --test-dir build_tests --output-on-failure

  unit-python:
    runs-on: ubuntu-latest
    steps:
      - uses: actions/checkout@v4
      - uses: astral-sh/setup-uv@v4
      - name: Install dependencies
        run: uv sync
      - name: Lint
        run: |
          uv run ruff check tests/unit_python/
          uv run ruff format --check tests/unit_python/
      - name: Run codegen unit tests
        run: uv run python -m pytest tests/unit_python/ -q
```
