#!/bin/sh
# Reproduce the Jerry boot reset loop and capture the faulting state.
#
# Precondition: both NS and Secure images are already flashed with
#   uv run python tools/build.py flash --profile debug --sn <SN>
# (this script does NOT flash; it only attaches and inspects).
#
# Failure signature (3/3 captures + 1 post-flash capture):
#   - "[Network] SNTP client started" is the last RTT line before each reset.
#   - Faulting NS PC = 0x081002FE (DSB after PENDSVSET in _tx_thread_schedule).
#   - Secure HardFault entered with HFSR.FORCED, CFSR=0, SFSR=0.
#
# Usage: tools/reproduce_pendsv_fault.sh <ST-LINK SN>

set -eu

SN="${1:?usage: $0 <ST-LINK SN>}"
PROJECT_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$PROJECT_ROOT"

OCD=/opt/st/stm32cubeide_1.18.0/plugins/com.st.stm32cube.ide.mcu.externaltools.openocd.linux64_2.4.100.202501161620/tools/bin/openocd
SCR=/opt/st/stm32cubeide_1.18.0/plugins/com.st.stm32cube.ide.mcu.debug.openocd_2.3.100.202501240831/resources/openocd/st_scripts
GDB=/home/a0500224local/st/stm32cubeclt_1.21.0/GNU-tools-for-STM32/bin/arm-none-eabi-gdb
NS_ELF=build/stm-Debug/application/jerry_app.elf
S_ELF=build/stm-Debug/application/bsp/stm/stm32h563/jerry_secure_app.elf
OCD_LOG=build/stm-Debug/reproduce_pendsv_fault_ocd.log
GDB_SCRIPT=build/stm-Debug/reproduce_pendsv_fault.gdb

cat > "$GDB_SCRIPT" <<EOF
set pagination off
set confirm off
file $S_ELF
target extended-remote localhost:3333
monitor reset halt
hbreak HardFault_Handler
continue
echo \n===== SECURE HARDFAULT ENTERED =====\n
printf "SFSR=0x%08x SFAR=0x%08x CFSR=0x%08x HFSR=0x%08x\n", *(unsigned int*)0xE000EDE4, *(unsigned int*)0xE000EDE8, *(unsigned int*)0xE000ED28, *(unsigned int*)0xE000ED2C
echo \n===== NS MSP STACKED FRAME (r0 r1 r2 r3 r12 lr pc xpsr) =====\n
x/8wx 0x2009ffc8
EOF

"$OCD" -s "$SCR" -c "adapter serial $SN" \
  -f stm32h563_openocd.cfg \
  -c "telnet_port disabled; tcl_port disabled" > "$OCD_LOG" 2>&1 &
OCD_PID=$!
sleep 4

timeout 90 "$GDB" -batch -x "$GDB_SCRIPT" 2>&1 | grep -v '^warning: ' || true

kill "$OCD_PID" 2>/dev/null || true
wait "$OCD_PID" 2>/dev/null || true
echo "OpenOCD log: $OCD_LOG"
