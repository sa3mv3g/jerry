# Code Review: ThreadX/NetX Duo Migration (`92-port-to-threadx-os` vs `origin/main`)

This report records the code-review findings for the `92-port-to-threadx-os` branch of the STM32H563 Jerry firmware. The branch migrates networking from lwIP/FreeRTOS to NetX Duo/ThreadX. It is a documentation-only artifact: no source files were changed as part of this review, and no issues were fixed.

## Scope

- Diff reviewed: `git diff origin/main...HEAD` (71 files) plus working-tree state at review time.
- Reviewed along three axes by independent sub-agents:
  - Standards compliance
  - Spec compliance (against [`plans/netxduo_migration_plan.md`](plans/netxduo_migration_plan.md))
  - Logical/runtime correctness

## 1. Standards Review

**Caveat**: this sub-agent's tool access did not include git diff/log/status, so it reviewed via file spot-checks rather than the full diff. Treat as a partial sample.

### Hard violations

None confirmed. No `malloc`/`calloc`/`realloc`/`free`/`pvPortMalloc` was found in first-party `application/**/*.[chsS]`, so the "no dynamic allocation" rule in [`AGENTS.md`](AGENTS.md) holds where checked.

### Judgement calls

- [`application/bsp/stm/stm32h563/Secure/Core/Src/main.c:213-214`](application/bsp/stm/stm32h563/Secure/Core/Src/main.c:213) — `MPCBB_Area_Desc.SecureRWIllegalMode` / `InvertSecureState` sit outside any `USER CODE` block. If hand-edited, they will be lost on CubeMX regeneration. Verify against generator output.
- [`application/bsp/bsp.h:576-577`](application/bsp/bsp.h:576) — doc comment still says "duty cycle". [`CONTEXT.md`](CONTEXT.md) renamed this concept to **Amplitude**.
- [`.gitignore:71`](.gitignore:71) — lists lwIP/FreeRTOS/CMSIS/libmodbus but has no NetX Duo/ThreadX entries. Confirm those are gitignored if they are auto-pulled. [`AGENTS.md`](AGENTS.md) requires 3p dependencies under `application/dependencies/` to be auto-pulled and gitignored.
- `application/bsp/lan8742/Release_Notes.html` and `application/bsp/lan8742/_htmresc/*.css|*.svg` — vendor doc/asset files are committed. They are not needed for the build and contradict the "don't commit 3p vendor cruft" spirit of [`AGENTS.md`](AGENTS.md).
- Commit messages (`save`, `half porting to threadx`, `build happend`) do not match the `<type>(<scope>): <description>` + Signed-off-by format in [`refs/commit_message_generation_prompt.md`](refs/commit_message_generation_prompt.md). Recommend squash/reword before merge.
- [`application/bsp/stm/stm32h563/.mxproject`](application/bsp/stm/stm32h563/.mxproject) and the `Makefile/` tree look like generator output or an alternate build system. Confirm they are intentional, since [`AGENTS.md`](AGENTS.md) says build artifacts should not be committed.

## 2. Spec Review

Reviewed against [`plans/netxduo_migration_plan.md`](plans/netxduo_migration_plan.md).

### (a) Missing / partial

- §2/§4 planned a `network.h`/`network.c` facade (`Network_GetIp()`, `Network_PrintStats()`). It is not present; the logic lives directly in [`application/src/network_task.c`](application/src/network_task.c).
- §5.2 planned an `nx_port/CMakeLists.txt` target. It is absent.
- §5.3 planned `NX_USER_FILE` / `NXD_ENABLE_BSD OFF` CMake settings. They are absent from [`config/threadx_config.cmake`](config/threadx_config.cmake).
- §3.1/§4/R4 planned a `.NetXPoolSection` placement in the `.eth_dma_mem` linker section. It is absent from [`application/bsp/stm/stm32h563/NonSecure/STM32H563xx_FLASH_ns.ld:137`](application/bsp/stm/stm32h563/NonSecure/STM32H563xx_FLASH_ns.ld:137). DMA reachability and MPU sizing are unverified.
- §3.2 planned `NX_DISABLE_IPV6`, `NX_DHCP_THREAD_STACK_SIZE 2048`, `NX_ARP_EXPIRATION_RATE`, and `NX_TCP_ACK_EVERY_N_PACKETS`. They are absent from [`application/inc/nx_user.h`](application/inc/nx_user.h).
- §3.1 planned a Network task stack bump to 2048B. It is still 1KB in [`application/inc/app_tasks.h:40`](application/inc/app_tasks.h:40).
- §5.1.8/§6 planned a `JERRY_NET_STACK` build switch (LWIP|NETX). It is absent. The lwIP tree was fully deleted, so no fallback path exists.
- §2.2.7/Q3 echo server on port 7 (marked "optional" in the plan) was removed with no recorded decision.

### (b) Scope creep (spec-silent changes)

- New `tx_initialize_low_level.S` (VTOR intentionally not written) and TIM6 → `BSP_TickHook()` wiring. This is sound engineering, but it is not mentioned in the plan.
- `TX_SINGLE_MODE_NON_SECURE` in [`application/inc/tx_user.h:167`](application/inc/tx_user.h:167) is an architectural decision made mid-implementation and is undocumented in the plan.
- Unrelated touches:
  - [`tools/syslog_server.py`](tools/syslog_server.py)
  - [`tools/visualize_sinewave.py`](tools/visualize_sinewave.py)
  - [`tools/reproduce_half_open.py`](tools/reproduce_half_open.py)
  - [`config/cmsis_dsp_config.cmake`](config/cmsis_dsp_config.cmake)
  - [`application/src/lcd_manager.c`](application/src/lcd_manager.c) (+146 lines)
  - [`application/src/digital_output.c`](application/src/digital_output.c)
  - [`application/src/register_lock.c`](application/src/register_lock.c)
  - Vendored `lan8742` HTML/SVG/CSS
- `FreeRTOSConfig.h` was deleted, while plan §1.1.9 implies some FreeRTOS-compat APIs remain in use. This is a potential contradiction.

### (c) Implemented but wrong/risky

- §1.3/§3.2 keep-alive: `NX_ENABLE_TCP_KEEPALIVE` is defined, but per-socket arming is unverified.
- §5.1.5/R7 "remove `netxduo`/`azrtos::threadx` from `--whole-archive`" is unverified in [`application/CMakeLists.txt:259`](application/CMakeLists.txt:259).
- §2.6 "logging must use `NX_NO_WAIT` so it never starves Modbus": the wait argument on packet allocation in [`application/src/logging.c:353`](application/src/logging.c:353) is unverified.
- §2.3 link-state handling: mDNS gating and DHCP re-init on link-up are only partially verified in [`application/src/network_task.c:266`](application/src/network_task.c:266).

**Note resolved during follow-up**: the suspected `TX_TIMER_THREAD_STACK_SIZE ????` placeholder in [`application/inc/tx_user.h:90`](application/inc/tx_user.h:90) was investigated and confirmed to be inside a `/* ... */` comment block copied from the stock ThreadX template. It is inactive and not a defect.

## 3. Logical / Runtime Correctness Review

This review focused purely on correctness bugs (concurrency, buffer/pointer handling, error-code handling, logic inversions, state-machine correctness), not on style or spec compliance.

### Critical (will misbehave/crash/corrupt data)

1. [`application/src/network_task.c:292`](application/src/network_task.c:292) — The network thread never sets `APPTASK_NETWORK_TASK_EVENT_MASK`. Every other thread (Log, Modbus, Fota, Monitor, LCD) waits on the combined `APPTASK_ALL_TASK_EVENT_MASK` and never proceeds past startup.
2. [`application/bsp/stm/stm32h563/NonSecure/Core/Src/main.c:918`](application/bsp/stm/stm32h563/NonSecure/Core/Src/main.c:918) / [`application/src/main.c:417`](application/src/main.c:417) — TIM6 (HAL timebase) starts in `HAL_Init()`/`BSP_Init()` before `tx_kernel_enter()`. Its ISR calls `_tx_timer_interrupt()`, which dereferences `*_tx_timer_current_ptr`, still NULL at that point. This is a null-pointer dereference in interrupt context before the scheduler exists. Expect a HardFault or corrupted ThreadX internal lists at boot.
3. TIM6 runs at 1 kHz ([`application/bsp/stm/stm32h563/NonSecure/Core/Src/stm32h5xx_hal_timebase_tim.c:80`](application/bsp/stm/stm32h563/NonSecure/Core/Src/stm32h5xx_hal_timebase_tim.c:80)), but `TX_TIMER_TICKS_PER_SECOND` is still the ThreadX default (100). ThreadX time runs 10× too fast. Every `TX_MS_TO_TICKS` timeout, the I2C mutex timeout (10ms instead of 100ms), and NetX's internal periodic timers are all off by 10×.
4. [`application/src/main.c:346`](application/src/main.c:346) — `tx_event_flags_get(..., TX_WAIT_FOREVER)` is called from `tx_application_define` (ThreadX init context, before the scheduler runs) and returns `TX_WAIT_ERROR` immediately. The return value is ignored. As a result, `DigitalOutput_Init()` / `DigitalOutput_SyncLcd()` run too early, and their I2C mutex acquisition also fails. Digital outputs and LCD are never initialized.

### Moderate (incorrect under some conditions)

5. [`application/src/logging.c:368`](application/src/logging.c:368), [`application/src/modbus_task.c:645`](application/src/modbus_task.c:645) — On `nx_udp_socket_send` / `nx_tcp_socket_send` failure, the packet is not released. NetX only transfers ownership on success. With a 9-packet pool, a handful of send failures exhausts it.
6. [`application/src/logging.c:326`](application/src/logging.c:326) — The syslog destination uses `sntp_server_ip`. If it is 0, every send fails and leaks a packet, so the pool is exhausted within seconds.
7. [`application/src/modbus_task.c:418`](application/src/modbus_task.c:418) — `NX_CONNECTION_PENDING` from `nx_tcp_server_socket_relisten` is treated as failure, which incorrectly unlistens and drops a queued client.
8. [`application/src/modbus_task.c:444`](application/src/modbus_task.c:444) — An ordinary accept timeout falls into the error branch, sleeping `MODBUS_LISTEN_RETRY_MS` (5s) before retrying. New connections can stall for up to 5s.
9. [`application/src/modbus_task.c:333`](application/src/modbus_task.c:333) — `nx_tcp_socket_disconnect` is called from the IWDG early-wakeup interrupt. NetX only permits this from thread context, so it returns `NX_CALLER_ERROR` and the abort-before-reset path silently never runs.
10. [`application/src/network_sync.c:32`](application/src/network_sync.c:32), [`application/bsp/stm/bsp_i2c/bsp_i2c.c:37`](application/bsp/stm/bsp_i2c/bsp_i2c.c:37) — The event group and mutex are created in `main()` before `tx_kernel_enter()`. ThreadX init clears its "created objects" bookkeeping afterward, so these drop off debugger/duplicate-create visibility. This is functionally harmless but misleading for diagnostics.
11. [`application/inc/app_tasks.h:291`](application/inc/app_tasks.h:291) — All threads get a 1KB stack. The Modbus thread's `%.6f` float logging via `vsnprintf` over 256B+32B local buffers risks stack overflow under newlib's float formatting cost.

### Minor

12. [`application/src/register_lock.c:26`](application/src/register_lock.c:26) — If mutex creation fails, acquire/release silently no-op, leaving register access unprotected with no error surfaced.
13. [`application/src/network_task.c:127`](application/src/network_task.c:127) — The SNTP client is created but never deleted if a later setup step fails.
14. [`application/src/logging.c:33`](application/src/logging.c:33) — `SYSLOG_PRI` macro arguments are not parenthesized (operator-precedence hazard).

### Why this matters together

Findings #1–#4 compound and are likely boot-blocking. The tick-rate mismatch (#3) would make every timeout 10× faster. The premature timer interrupt (#2) can fault before `tx_kernel_enter()` completes. Even if both of those are survived, the missing event flag (#1) and the init-context event-flag wait (#4) would leave most of the application's threads permanently blocked or partially initialized. Given the project's earlier report that the firmware links and boots, these need to be reconciled against actual observed hardware behavior. Some of these may be masked by timing coincidences.

## Recommended Next Steps

1. Confirm each Critical finding (#1–#4) against actual hardware/RTT log behavior before applying fixes.
2. Prioritize fixes in this order: tick-rate mismatch (#3) → premature timer interrupt (#2) → missing event flag (#1) → init-context event-flag wait (#4).
3. Address Moderate findings (#5–#11) as a follow-up pass, focused on NetX packet lifecycle correctness.
4. Revisit Spec gaps (section 2a) and decide which are still required versus intentionally dropped. Document decisions in [`plans/netxduo_migration_plan.md`](plans/netxduo_migration_plan.md).
5. Clean up Standards judgement calls (section 1) opportunistically, especially commit message rewording before merge.
