# Jerry

Jerry is a data acquisition firmware designed for microcontrollers, specifically targeting the STM32H5xxx series. It is built with high reliability and security in mind, utilizing ThreadX and NetX Duo with static allocation and adhering to strict coding standards.

## Project Architecture

-   **Firmware**: C and Assembly (No dynamic memory allocation).
-   **OS**: ThreadX (Statically allocated), with NetX Duo networking.
-   **Build System**: CMake.
-   **Tooling**: Python scripts managed by `uv`.
-   **Testing**: Unity (Firmware), Pytest (Tools).

## Key Features

-   **System Monitoring**: Stack overflow and usage tracking.
-   **FOTA**: Secure Firmware Over The Air updates.
-   **Communication**:
    -   Modbus TCP/IP (Ethernet).
    -   Modbus RTU (UART).
    -   Logging via dedicated UART.
-   **I/O Capabilities**:
    -   8x Digital Inputs.
    -   16x Digital Outputs.
    -   4x ADC Inputs.
    -   4x PWM Outputs.

## Development Setup

### Prerequisites

Assumption is that all the tools listed below are on terminal path.

-   **CMake**: >= 3.20
-   **Python**: >= 3.10
-   **uv**: Python project manager.
-   **Ninja**: Ninja build system
-   **CppCheck**: Cppcheck (https://cppcheck.sourceforge.io/) is used for static analysis. During installation, ensure you select the option to install Python addons (MISRA, etc.), or manually download them from the [cppcheck GitHub repository](https://github.com/danmar/cppcheck/tree/main/addons).

Vendor specific tools:
-   **STM32CubeCLT**: expects `STM32CLT_PATH` environment variable in shell.
-   **STM32CubeIDE**: expects `STM32CubeIDE` environment variable in shell.

### Build Instructions

The project uses [`tools/build.py`](tools/build.py) as the single source of truth for build
configuration. It wraps CMake + Ninja and accepts human-friendly `--vendor` and `--profile`
arguments.

1.  **Debug build** (default):
    ```bash
    uv run python tools/build.py
    ```

2.  **Release build** (fully stripped, no debug symbols):
    ```bash
    uv run python tools/build.py --profile release
    ```

    The Release build automatically runs these additional steps:
    -   **PRE-BUILD**: `clang-format` — code style is enforced before compilation.
        The build aborts if any file is not correctly formatted.
    -   **POST-BUILD**: `cppcheck` with MISRA C:2012 addon — static analysis report
        written to `build/stm-Release/cppcheck_report*.txt`.
    -   **POST-BUILD**: `lizard` — cyclomatic complexity report written to
        `build/stm-Release/lizrad_report.xml`.

3.  **Explicit vendor + profile**:
    ```bash
    uv run python tools/build.py --vendor stm --profile release
    ```

This will produce two binaries:

-   Debug:
    -   `build/stm-Debug/application/bsp/stm/stm32h563/jerry_secure_app.elf` (Secure Application)
    -   `build/stm-Debug/application/jerry_app.elf` (Non-Secure Application)
-   Release (stripped):
    -   `build/stm-Release/application/bsp/stm/stm32h563/jerry_secure_app.elf`
    -   `build/stm-Release/application/jerry_app.elf`

Each build type gets its own directory under `build/` — e.g. `build/stm-Debug/`,
`build/stm-Release/`, `build/stm-RelWithDebInfo/`, `build/stm-MinSizeRel/`.

### Build Script Reference

```
uv run python tools/build.py [COMMAND] [OPTIONS]

Commands:
  configure     Run CMake configure only
  build         Configure (if needed) + build jerry_app  [default]
  clean         Remove build directory for selected vendor/profile
  clean-all     Remove all build directories
  flash         Flash firmware to device
  lint          Run all static analysis tools
  format        Run clang-format on C/C++ and Python sources
  package       Build + create CPack ZIP package

Options:
  --vendor stm                  Microcontroller vendor (default: stm)
  --profile debug|release|...   Build profile (default: debug)
  --reconfigure                 Force re-run of CMake configure
  --enable-i2c-scan             Enable I2C bus scanning at startup
  --cppcheck-addons             Enable cppcheck MISRA and naming addons
  --disable-modbus-rtu          Disable Modbus RTU protocol
  --disable-modbus-ascii        Disable Modbus ASCII protocol
  --disable-modbus-tcp          Disable Modbus TCP protocol
  --cmake-arg -DKEY=VALUE       Pass additional CMake -D argument (repeatable)
```

### CMake Configuration Options

The following options are managed by `tools/build.py` and passed to CMake automatically.
They can also be overridden via `--cmake-arg` for advanced use.

#### Core Options

| Option | Default | Description |
|--------|---------|-------------|
| `VENDOR` | `stm` | Microcontroller vendor selection |
| `CMAKE_BUILD_TYPE` | `Debug` | Build type: `Debug`, `Release`, `RelWithDebInfo`, `MinSizeRel` |
| `CPPCHECK_USE_ADDONS` | `OFF` | Enable cppcheck MISRA and naming addons |
| `PYTHON_EXECUTABLE` | Auto-detected | Python interpreter for cppcheck addons (`py` on Windows, `python3` on Unix) |
| `UV_COMMAND` | `uv` | Command to invoke uv (e.g., `uv` or `py;-m;uv` for Windows) |

#### Diagnostic Options

| Option | Default | Description |
|--------|---------|-------------|
| `ENABLE_I2C_DEVICE_SCAN` | `OFF` | Enable I2C bus scanning at startup to detect connected devices |

**Example with optional features:**
```bash
uv run python tools/build.py --profile debug --enable-i2c-scan --cppcheck-addons
```

**Advanced: pass raw CMake flags:**
```bash
uv run python tools/build.py --cmake-arg "-DCMAKE_VERBOSE_MAKEFILE=ON"
```

**I2C Device Scanner:**
When `--enable-i2c-scan` is passed, the firmware will scan the I2C bus at startup and print all
detected device addresses to the console. This is useful for hardware debugging and device
discovery. See [I2C Device Scan Feature Documentation](docs/I2C_DEVICE_SCAN_FEATURE.md) for
detailed usage instructions.

## Available Commands

This project leverages `tools/build.py` and CMake custom targets to integrate quality assurance
tools.

### Code Formatting

Format C/C++ and Python code:
```bash
uv run python tools/build.py format
```

### Static Analysis & Linting

Run all quality checks (CppCheck, Lizard, Pylint, Ruff):
```bash
uv run python tools/build.py lint
```

Run individual tools:

-   **CppCheck** (Static Analysis):
    ```bash
    cmake --build build/stm-Debug --target cppcheck
    ```
-   **CppCheck with MISRA** (MISRA C:2012 Compliance):
    ```bash
    # Configure with MISRA addon enabled
    uv run python tools/build.py configure --cppcheck-addons

    # Run cppcheck with MISRA checking
    cmake --build build/stm-Debug --target cppcheck

    # View MISRA violations (Windows)
    type build\stm-Debug\cppcheck_report.txt | findstr /i "misra"

    # View MISRA violations (Linux/macOS)
    grep -i "misra" build/stm-Debug/cppcheck_report.txt
    ```
    **Note:** MISRA checking requires:
    - cppcheck with MISRA addon installed (typically at `<cppcheck-install>/share/cppcheck/addons/misra.py`)
    - Python interpreter (auto-detected, or override with `--cmake-arg "-DPYTHON_EXECUTABLE=/path/to/python"`)
    - MISRA rule texts file at `refs/misra_c_2012__headlines_for_cppcheck.txt`

-   **Lizard** (Complexity Metrics):
    ```bash
    cmake --build build/stm-Debug --target lizard
    ```
-   **Pylint** (Python Linting):
    ```bash
    cmake --build build/stm-Debug --target pylint
    ```
-   **Ruff** (Python Formatting/Linting):
    ```bash
    cmake --build build/stm-Debug --target ruff
    ```

## Coding Standards

-   **C/C++**: [Google CPP Coding Style](refs/cpp_coding_style.md)
-   **Python**: [Google Python Coding Style](refs/python_coding_style.md)
-   **Shell**: [Google Shell Coding Style](refs/shell_style_guide.md)

## Modbus Library

Jerry includes a custom Modbus library supporting RTU, ASCII, and TCP/IP protocols. The library is designed following SOLID principles with a callback-based architecture for maximum flexibility.

### Features

- **Protocol Support**: Modbus RTU, ASCII, and TCP/IP
- **Operating Modes**: Slave (Server) and Master (Client)
- **Function Codes**: FC01-FC06, FC15, FC16 (Read/Write Coils, Discrete Inputs, Holding Registers, Input Registers)
- **No Dynamic Allocation**: All memory is statically allocated
- **ThreadX Compatible**: Thread-safe design with static allocation

### Architecture

```
┌─────────────────────────────────────────────────────────────┐
│                    Application Layer                         │
│              (User Callbacks & Register Data)                │
├─────────────────────────────────────────────────────────────┤
│                      Core Layer                              │
│           (modbus_core.c, modbus_pdu.c)                     │
├─────────────────────────────────────────────────────────────┤
│                    Protocol Layer                            │
│      (modbus_rtu.c, modbus_ascii.c, modbus_tcp.c)           │
├─────────────────────────────────────────────────────────────┤
│                    Utility Layer                             │
│            (modbus_crc.c, modbus_lrc.c)                     │
└─────────────────────────────────────────────────────────────┘
```

### Code Generation Tool

A Python-based code generator is provided to create register definitions from JSON configuration:

```bash
# Install dependencies
pip install jinja2 jsonschema

# Generate code from JSON configuration
python tools/modbus_codegen/modbus_codegen.py \
    tools/modbus_codegen/examples/jerry_registers.json \
    --output-dir application/src/generated
```

This generates:
- `<device>_registers.h` - Register address definitions and data structures
- `<device>_registers.c` - Register data storage and initialization
- `<device>_callbacks.c` - Modbus callback implementations

### Modbus CMake Options

| Option | Default | Description |
|--------|---------|-------------|
| `MODBUS_ENABLE_RTU` | `ON` | Enable Modbus RTU protocol support |
| `MODBUS_ENABLE_ASCII` | `ON` | Enable Modbus ASCII protocol support |
| `MODBUS_ENABLE_TCP` | `ON` | Enable Modbus TCP/IP protocol support |

### Usage Example

```c
#include "modbus.h"
#include "modbus_callbacks.h"

/* Initialize Modbus context */
modbus_context_t* ctx;
modbus_config_t config = {
    .mode = MODBUS_MODE_SLAVE,
    .protocol = MODBUS_PROTOCOL_TCP,
    .unit_id = 1,
    .response_timeout_ms = 1000,
};

modbus_init(&ctx, &config);

/* Process incoming request (in your communication task) */
modbus_adu_t request, response;
bool send_response;

/* Parse received frame into request ADU */
modbus_tcp_parse_frame(rx_buffer, rx_length, &request);

/* Process request and generate response */
modbus_slave_process_adu(ctx, &request, &response, &send_response);

/* Build response frame */
if (send_response) {
    modbus_tcp_build_frame(&response, tx_buffer, sizeof(tx_buffer), &tx_length);
    /* Send tx_buffer... */
}
```

### 32-bit Register Atomicity Contract

32-bit values (floats and unsigned integers) in Jerry's Modbus implementation span two consecutive 16-bit registers. To ensure atomic reads and avoid data tearing, **masters MUST read both registers in a single Modbus transaction**.

#### Affected Registers

**Holding Registers (FC03):**
- PWM 0-3 Frequency (uint32, high-word-first)
- App Build Number (uint32, high-word-first)
- System Tick (uint32, high-word-first)
- ADC 0-3 Calibration: Scale Factor, Offset Term, Dead Zone (float32, memory order)

**Input Registers (FC04):**
- ADC 0-3 Calibrated Values (float32, memory order)
- App Build Number (uint32, high-word-first)

#### Word Order Convention

Two different byte-order conventions are used to maintain compatibility with existing masters:

1. **Float32 (IEEE 754)**: Memory order via union
   - Register N: `u16[0]` (first word)
   - Register N+1: `u16[1]` (second word)

2. **Uint32**: High-word-first (big-endian)
   - Register N: `(value >> 16) & 0xFFFF` (high word)
   - Register N+1: `value & 0xFFFF` (low word)

#### Example: Reading PWM 0 Frequency (uint32)

```python
# Correct: Single transaction reads both registers atomically
client = ModbusClient(host='192.168.1.100')
regs = client.read_holding_registers(
    address=JERRY_DEVICE_HR_PWM_0_FREQUENCY,
    count=2
)
high_word = regs[0]
low_word = regs[1]
frequency = (high_word << 16) | low_word

# Incorrect: Separate transactions risk tearing if value changes
high = client.read_holding_registers(JERRY_DEVICE_HR_PWM_0_FREQUENCY, 1)[0]
low = client.read_holding_registers(JERRY_DEVICE_HR_PWM_0_FREQUENCY + 1, 1)[0]
# If frequency changes between reads, high and low come from different snapshots
```

## Vendor Specific Notes

### STM32H563 (NUCLEO-H563ZI)

#### Pin Mapping

The following tables show the pin assignments for the NUCLEO-H563ZI board.

##### Digital Inputs (DI0-DI7)

| Channel | MCU Pin | GPIO Port | Nucleo Connector | Pin Number | Modbus Address (FC02) |
|---------|---------|-----------|------------------|------------|----------------------|
| DI0 | PB2 | GPIOB | CN10 | 22 | 0 |
| DI1 | PE9 | GPIOE | CN10 | 4 | 1 |
| DI2 | PF2 | GPIOF | CN9 | 28 | 2 |
| DI3 | PF1 | GPIOF | CN9 | 26 | 3 |
| DI4 | PF0 | GPIOF | CN9 | 24 | 4 |
| DI5 | PD0 | GPIOD | CN9 | 25 | 5 |
| DI6 | PD1 | GPIOD | CN9 | 27 | 6 |
| DI7 | PG0 | GPIOG | CN10 | 30 | 7 |

**Note:** All digital inputs are configured as GPIO inputs with no internal pull-up/pull-down resistors (`GPIO_NOPULL`). External pull resistors may be required depending on your signal source.

##### Digital Outputs (DO0-DO15)

Digital outputs are controlled via I2C GPIO expanders (PCF8574 and PCF8574A).

| Channel | I2C Device | I2C Address | Bit | Modbus Address (FC05/FC15) |
|---------|------------|-------------|-----|---------------------------|
| DO0 | PCF8574 | 0x20 | 0 | 0 |
| DO1 | PCF8574 | 0x20 | 1 | 1 |
| DO2 | PCF8574 | 0x20 | 2 | 2 |
| DO3 | PCF8574 | 0x20 | 3 | 3 |
| DO4 | PCF8574 | 0x20 | 4 | 4 |
| DO5 | PCF8574 | 0x20 | 5 | 5 |
| DO6 | PCF8574 | 0x20 | 6 | 6 |
| DO7 | PCF8574 | 0x20 | 7 | 7 |
| DO8 | PCF8574A | 0x21 | 0 | 8 |
| DO9 | PCF8574A | 0x21 | 1 | 9 |
| DO10 | PCF8574A | 0x21 | 2 | 10 |
| DO11 | PCF8574A | 0x21 | 3 | 11 |
| DO12 | PCF8574A | 0x21 | 4 | 12 |
| DO13 | PCF8574A | 0x21 | 5 | 13 |
| DO14 | PCF8574A | 0x21 | 6 | 14 |
| DO15 | PCF8574A | 0x21 | 7 | 15 |

**Note:** I2C3 is used for communication with the GPIO expanders (SDA: PB4, SCL: PA8).

##### Analog Inputs (ADC1)

| Channel | MCU Pin | ADC Channel | Nucleo Connector | Pin Number | Modbus Address (FC03) |
|---------|---------|-------------|------------------|------------|----------------------|
| A0 | PF11 | ADC1_IN2 | CN9 | 9 | 12 |
| A1 | PA6 | ADC1_IN3 | CN12 | 12 | 13 |
| A2 | PC0 | ADC1_IN10 | CN9 | 3 | 14 |
| A3 | PC2 | ADC1_IN12 | CN9 | 5 | 15 |
| A4 | PC3 | ADC1_IN13 | CN9 | 7 | - |
| A5 | PB1 | ADC1_IN5 | CN10 | 24 | - |

**Note:** ADC values are filtered using a 12-stage biquad cascade filter (4th order Butterworth LPF + 10 notch filters for 50Hz mains rejection). The filter runs continuously at 10kHz.

##### Device Address Selection Pins (DEVADDR0-DEVADDR3)

The device address is configured via 4 GPIO input pins with internal pull-up resistors. These pins allow setting a unique Modbus unit ID for each device in a multi-device setup.

| Pin Name | MCU Pin | GPIO Port | Nucleo Connector | Pin Number | Pull Configuration |
|----------|---------|-----------|------------------|------------|-------------------|
| DEVADDR0 | PG14 | GPIOG | CN10 | 32 | Internal Pull-Up |
| DEVADDR1 | PE13 | GPIOE | CN10 | 10 | Internal Pull-Up |
| DEVADDR2 | PE14 | GPIOE | CN10 | 28 | Internal Pull-Up |
| DEVADDR3 | PE11 | GPIOE | CN10 | 6 | Internal Pull-Up |

**Note:** The device address is read as a 4-bit value (0-15) where DEVADDR0 is the LSB and DEVADDR3 is the MSB. Pins are active-low (connect to GND to set bit to 1). With all pins floating (pulled high), the device address is 0.

#### Device Configuration & Flashing (First Time Setup)

Since this project uses **TrustZone**, the STM32H563 device option bytes **MUST** be configured correctly before flashing. If the device is in a default state (TZEN=0), the application will not boot.

**WARNING:** Modifying Option Bytes, specifically enabling TZEN, may perform a mass erase of the flash memory.

##### 1. Enable TrustZone and Configure Secure Boot

Use `STM32_Programmer_CLI` (part of STM32CubeCLT) to set the Option Bytes. Here, it assumes that `STM32CubeCLT` is installed as this application sets up and put `STM32_Programmer_CLI` on terminal on path.

**Step 1: Enable TrustZone**
```bash
STM32_Programmer_CLI -c port=SWD -ob TZEN=0xB4
```
*Note: This enables TrustZone. The device may reset.*

**Step 2: Configure Secure Areas, Boot Address, and RAM Option Bytes**
Once TrustZone is enabled, you must define the Secure memory regions, Secure Boot Address, and RAM option bytes.
-   **Bank 1**: Secure (default behavior with `SECWM1_STRT=0`, `SECWM1_END=0x7F`).
-   **Bank 2**: Non-Secure (configured by `SECWM2_STRT=0x7F`, `SECWM2_END=0x0`).
-   **Secure Boot Address**: Points to the start of Secure Flash (Bank 1).
-   **SRAM3 ECC**: Enabled (`SRAM3_ECC=0x0`) for hardware ECC check on SRAM3.
-   **SRAM1 and SRAM3 Reset**: Erased on system reset (`SRAM1_3_RST=0x0`).

Run this command:
```bash
STM32_Programmer_CLI -c port=SWD -ob SECWM2_STRT=0x7F SECWM2_END=0x0 SECBOOTADD=0x0C0000 SRAM3_ECC=0x0 SRAM1_3_RST=0x0
```

##### 2. Flash the Firmware

You must flash **both** the Secure and Non-Secure applications.

Use the build script for a one-step flash (builds if needed, then flashes):
```bash
uv run python tools/build.py flash --profile release
```

Or flash manually after building:

**Flash Secure App (to 0x0C000000):**
```bash
STM32_Programmer_CLI -c port=SWD -w build/stm-Release/application/bsp/stm/stm32h563/jerry_secure_app.elf -v -rst
```

**Flash Non-Secure App (to 0x08100000):**
```bash
STM32_Programmer_CLI -c port=SWD -w build/stm-Release/application/jerry_app.elf -v -rst
```

> **Note:** Replace `stm-Release` with `stm-Debug` if flashing a debug build.

#### 3. Debugging tips

Although a sample vscode's cortex-debug extension configuration has been provided. It is in `.vscode/launch.json`. User can select `OpenOCD STM32H563` launch config in `Run and Debug` view of vscode.

However, the recommendation is to use STM32CubeIDE environment. To set up the debug configuration for this project, follow the following steps:
1. import any example of Nucleo-H563 board, here, `Nx_perf` example has been imported.
2. Open `debug configuration` of this project.
3. In `Debugger` tab, `Debug Probe` should be `ST-LINK (OpenOCD)`
4. In `Startup` tab, make sure to have the configs as per the following image
![Startup configs](refs/imgs/debug_configuration_statup.png)
    As per these settings, `Nx_Perf` app binary will not be loaded, but rather we are loading only the symbol of our non-secure application. **Imp:** this assumes that both secure and non-secure part of this application has been downloaded (see `Flash the Firmware` section). Also, it does not runs to any symbol or resumes.

Once the above debug configuration file has been set
1. download the both secure and non-secure part of this application (see `Flash the Firmware` section).
2. Debug the `Nx_perf` as `STM32 C/C++ Application`.

#### 4. System Timer (SysTick) Behavior

In this TrustZone configuration:
-   **Secure World**: Uses the standard **Core SysTick** timer for its timebase.
-   **Non-Secure World**: Uses **TIM6** (Basic Timer) for its timebase (HAL Tick).

**Behavior Fix**:
By default, the Secure SysTick remains active after jumping to the Non-Secure application, causing periodic interrupts that preempt the Non-Secure code. To prevent this overhead (if Secure world background tasks are not needed), the Secure SysTick is explicitly **disabled** (`SysTick->CTRL = 0`) in `Secure/Core/Src/main.c` immediately before the jump to the Non-Secure vector table.

#### 5. Diagnostic LED Patterns

The firmware uses the on-board **RED LED** (`LED_RED` on the NUCLEO-H563ZI) to signal fatal
runtime faults that cannot be reliably reported over the logging UART (for example, when the
fault has corrupted the stack). These patterns are produced by minimal, self-contained code that
does **not** depend on the RTOS scheduler or the logging subsystem.

| Condition | RED LED Pattern | Meaning |
|-----------|-----------------|---------|
| **Stack overflow** | **3 fast blinks (~150 ms each), then a ~1 s pause, repeating forever** | A ThreadX thread overflowed its stack (reported via `tx_thread_stack_error_notify` → `AppTask_StackErrorHook`). The system has halted with interrupts disabled. The 3-blink "SOS-style" burst is deliberately distinct from any normal activity blink so the fault is unmistakable. |

**What to do when you see the stack-overflow pattern:**
1. The device has halted and will not recover on its own — a power cycle / reset is required.
2. The overflow indicates a thread's stack is undersized. Increase the stack size passed to the
   relevant `tx_thread_create()` call and rebuild.
3. Check the thread's stack usage in a debugger (for example, with the ThreadX thread-info APIs) to
   find which thread is running low on stack before it overflows.

> **Note:** The pattern is identified by its *cadence* (3 blinks + long pause), not by precise
> timing. Busy-wait delays are tuned approximately to the core clock.

## TODO

1. Currently, `MX_Device.h` file has to be generated using the following command:
```bash
uv run tools/MX_Device_gen.py application/bsp/stm/stm32h563/stm32h563.ioc --logfile build/mx_device_gen.log.txt
```
This generation step is good to be automated.
