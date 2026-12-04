# lwIP → NetX Duo Migration Plan

Status: **PLAN — not yet implemented**. This is the plan the implementation subtasks follow.
Scope: remove lwIP completely from `jerry_app` and use Eclipse ThreadX NetX Duo (already fetched via `FCD_netxduo`) for all networking.

---

## 0. Summary of decisions

| Topic | Decision |
|---|---|
| Socket API for Modbus TCP / echo / syslog | **Native NetX Duo API** (`nx_tcp_*`, `nx_udp_*`). No BSD shim. |
| Modbus library (`application/dependencies/modbus`) | **No change to library code.** It has no socket dependency; only its CMake `lwip_stack` hook is removed. The transport lives in `modbus_task.c`. |
| DHCP | `nxd_dhcp_client` addon (`nx_dhcp_create/start`). |
| SNTP | `nxd_sntp_client` addon (unicast, time-update callback → `BSP_RTC_SetUnixTimestamp()`). |
| mDNS | **NetX Duo has an mDNS/DNS-SD addon** (`addons/mdns/nxd_mdns.c`, already compiled into `libnetxduo.a`). Use it to keep the `_modbus._tcp` service. Fallback: compile it out with `CMAKE_ENABLE_MDNS=OFF`. |
| Network-ready gating | Keep the `NetworkSync_*` API as a facade. Re-implement it on a ThreadX `TX_EVENT_FLAGS_GROUP` (no FreeRTOS shim). Bits are set by the new network task once `nx_ip_status_check(NX_IP_ADDRESS_RESOLVED)` succeeds. |
| Link monitoring | A **link-monitor loop is still needed**. The nx_port driver only reads PHY state on `NX_LINK_ENABLE` / `NX_LINK_GET_STATUS` requests. It does not poll. The network task polls every `NX_ETH_CABLE_CONNECTION_CHECK_PERIOD` ticks. |
| `nx_user.h` | New file `application/inc/nx_user.h`, next to `tx_user.h`. Wired through `NX_USER_FILE` in `config/threadx_config.cmake`. Today no project `nx_user.h` exists, so the build silently uses `nx_user_sample.h`. |
| nx_port driver build | New static library `nx_stm32_eth` built from `application/bsp/stm/nx_port/**`. Warnings are relaxed the same way as `stm32h563_bsp`, because this is vendor code. |
| lwIP + NetX side-by-side | **Not possible at link time.** Both `ethernetif.c` and `nx_stm32_eth_driver.c` define `HAL_ETH_RxAllocateCallback`, `HAL_ETH_RxLinkCallback`, `HAL_ETH_TxFreeCallback`, `HAL_ETH_RxCpltCallback` and `HAL_ETH_TxCpltCallback`. Migration therefore uses a **temporary CMake switch `JERRY_NET_STACK` (`LWIP`\|`NETX`)**, which is deleted in the final step. |

---

## 1. Findings from the audit

### 1.1 Build-system facts (important surprises)

1. **`lwip_stack` and `modbus_stack` are not CMake targets in the current tree.** [`application/CMakeLists.txt`](application/CMakeLists.txt:182) never calls `add_subdirectory(dependencies/lwip)` or `add_subdirectory(dependencies/modbus)`. The generated link line in `build/stm-Debug/build.ninja` is `-Wl,--whole-archive -llwip_stack ... -lmodbus_stack ...`, which are plain library-name lookups. `adc_filter` has the same problem (`-ladc_filter`). The current tree probably does not link from a clean build. **(Open question Q1.)**
2. **`build/stm-Debug` is stale.** It still compiles `application/src/nx_port/nx_stm32_eth_driver.c` (that was the old location, picked up by the `src/*.c` glob). The files now live in `application/bsp/stm/nx_port/` and are **not compiled by anything**. The `src/nx_port` include dir at [`application/CMakeLists.txt`](application/CMakeLists.txt:218) points to a directory that no longer exists.
3. **The NetX Duo target already exports `NX_INCLUDE_USER_DEFINE_FILE` (PUBLIC)** and the include dir `${netxduo_BINARY_DIR}/custom_inc`. Its CMake copies `NX_USER_FILE` into that dir and falls back to `common/inc/nx_user_sample.h`. The `-DNX_INCLUDE_USER_DEFINE_FILE` in [`application/CMakeLists.txt`](application/CMakeLists.txt:291) is therefore redundant. No `nx_user.h` exists anywhere in the source tree. The only copies are the sample-derived files in `build/stm-Debug/netxduo/custom_inc/nx_user.h` and `build/stm-Debug/_deps/fcd_netxduo-build/custom_inc/nx_user.h`, where every option is commented out.
4. `config/threadx_config.cmake` sets `THREADX_ARCH=cortex_m33`, `THREADX_TOOLCHAIN=gnu` and `NXD_ENABLE_FILE_SERVERS=OFF` before FetchContent. It is the correct place to add `NX_USER_FILE`.
5. NetX Duo addons (DHCP, DNS, SNTP, **mDNS**, etc.) are all compiled into `libnetxduo.a` unconditionally. The BSD layer is compiled only when `NXD_ENABLE_BSD=ON`, and it stays OFF.
6. Duplicate LAN8742 driver: `application/bsp/lan8742/lan8742.c` is compiled into `jerry_app` (through `APP_SOURCES` in [`application/bsp/CMakeLists.txt`](application/bsp/CMakeLists.txt:9)), and `application/dependencies/lwip/port/stm32h5/lan8742.c` is compiled into `lwip_stack`. Both are linked with `--whole-archive`. Deleting the lwIP port removes the duplicate. The nx_port PHY driver uses the shared `bsp/lan8742` copy.
7. `ETH_RX_DESC_CNT=8U` and `ETH_TX_DESC_CNT=8U` are PUBLIC defines of `stm32h563_bsp` ([`application/bsp/stm/stm32h563/CMakeLists.txt`](application/bsp/stm/stm32h563/CMakeLists.txt:104)). `heth.Init.RxBuffLen = 1524`. `MX_ETH_Init()` fills `heth.Init.MACAddr` via `ethernetif_get_mac_addr()`, which is defined in the CubeMX `NonSecure/Core/Src/main.c`. The nx driver reads the MAC from `heth.Init.MACAddr`, so this works unchanged.
8. ETH DMA memory: linker section `.eth_dma_mem` at `0x20050000` (`.RxDecripSection`, `.TxDecripSection`, `.driver.eth_mac0_rx_buf`, `.driver.eth_mac0_tx_buf`). `BSP_Init()` → `MPU_Config()` in [`application/bsp/stm/bsp.c`](application/bsp/stm/bsp.c:858) marks **32 KB** from `__eth_dma_start` non-cacheable.
9. RTOS: the app uses ThreadX directly (`tx_thread_create`, `tx_event_flags_*` in `main.c` and the task files). It also uses FreeRTOS APIs through the ThreadX FreeRTOS compatibility layer (`xSemaphoreCreate*Static`, `xEventGroupCreateStatic`, `xMessageBufferCreateStatic`, `xTaskCreateStatic`, `xTaskGetSchedulerState`). The lwIP `sys_arch.c` and `lwip_stack` link `freertos_kernel`.

### 1.2 lwIP touchpoint inventory

| File | What it does | lwIP dependency | NetX Duo replacement |
|---|---|---|---|
| `application/src/tcp_echo_task.c` | `tcpip_init`, static-IP/DHCP setup, `netif_add/set_default/set_up`, link callback, `dhcp_start`, waits for DHCP, LCD IP update, `NetworkSync_SignalTcpReady`, vEthernetTask (link poll + `lwip_stats.link`), TCP echo server on port 7 (netconn) | netconn, netif, dhcp, stats, ethernetif | Replace with a new network bring-up task: `nx_system_initialize` (in `tx_application_define`), `nx_packet_pool_create`, `nx_ip_create(..., nx_stm32_eth_driver, ...)`, `nx_arp_enable`, `nx_icmp_enable`, `nx_udp_enable`, `nx_tcp_enable`, `nx_dhcp_create/start`, `nx_ip_status_check`, link-poll loop. Echo server uses `nx_tcp_server_socket_*`. |
| `application/inc/tcp_echo_task.h` | `LWIP_STATUS_UP/INIT` macros | names only | Rename to `NET_STATUS_*` or delete (only used inside `tcp_echo_task.c`). |
| `application/src/modbus_task.c` | Modbus TCP server: netconn listen/accept/recv/write, pbuf-chain copy, `netconn_set_recvtimeout(1000)`, keep-alive via `pcb.tcp->keep_*`, `tcp_nagle_disable`, `tcp_abort()` in `App_ModbusThread_AbortAllConnections`, `lwip_stats.memp[MEMP_NETCONN]` | netconn, netbuf, pbuf, tcp pcb internals, stats | `nx_tcp_socket_create`, `nx_tcp_server_socket_listen/accept/unaccept/relisten`, `nx_tcp_socket_receive(wait = 1 s)`, `nx_packet_data_retrieve` (or walk the `nx_packet_next` chain), `nx_tcp_socket_send`, `nx_tcp_socket_disconnect`. Keep-alive comes from `NX_ENABLE_TCP_KEEPALIVE` (global timings in `nx_user.h`). NetX has no Nagle, so nothing to disable. Abort uses `nx_tcp_socket_disconnect(NX_NO_WAIT)`. |
| `application/src/logging_task.c` | Syslog: netconn UDP, connect to `sntp_server_ip:514`, netbuf send | netconn, netbuf, ip_addr | `nx_udp_socket_create`, `nx_udp_socket_bind(NX_ANY_PORT)`, `nx_packet_allocate(NX_UDP_PACKET)`, `nx_packet_data_append`, `nx_udp_socket_send(dest, 514)`. |
| `application/src/logging_port.c` | Formats the log line, RTT write, calls `Applog_Syslog()` | **none** | Unchanged. |
| `application/src/main.c` | Includes `lwip/mem.h`, `memp.h`, `stats.h`. Defines `print_lwip_memory_stats()` and `check_lwip_memory_critical()`. Calls `NetworkSync_Init()`. Owns `tx_application_define`. | stats | Delete the lwIP stats functions. Add `nx_system_initialize()` in `tx_application_define`. Add `Network_PrintStats()` / `Network_IsMemoryCritical()` using `nx_packet_pool_info_get`, `nx_ip_info_get` and `nx_tcp_info_get`. |
| `application/src/monitor_task.c` | Includes `lwip/stats.h`. `check_lwip_errors()` (mem/pbuf/tcp_seg/tcp_pcb/netconn err counters). Calls `print_lwip_memory_stats()`. | stats | Rewrite using `nx_packet_pool_info_get()` (`empty_pool_requests`, `invalid_packet_releases`) and the new `Network_*` diagnostics. |
| `application/src/network_sync.c` / `inc/network_sync.h` | FreeRTOS event group: TCP-ready and DHCP-ready bits, 1 s waits | FreeRTOS (not lwIP) | Keep the API. Re-implement on a `TX_EVENT_FLAGS_GROUP` and return `UINT`/`bool` instead of `BaseType_t`. Update the 3 callers (`tcp_echo_task.c`, `modbus_task.c`, `logging_task.c`). |
| `application/inc/ip_specs.h` | Static IP macros | none | Keep. Build the `ULONG` with `IP_ADDRESS(a,b,c,d)`. |
| `application/src/rtc_manager.c` | `BSP_RTC_SetUnixTimestamp(sec, us)` (target of lwIP `SNTP_SET_SYSTEM_TIME_US`) | indirectly (lwipopts.h) | Keep. Call it from the NetX SNTP time-update callback. |
| `application/src/modbus_device_callbacks.c` | `sntp_server_ip` register / `sntp_commit` coil | none (register names only) | Unchanged. The optional enhancement is to restart the SNTP client when the commit coil changes. |
| `application/src/fota_task.c` | Empty skeleton loop | **none** | No change. Future FOTA download will use `nx_tcp_client_socket_*` or the NetX HTTP/web client addon. |
| `application/dependencies/lwip/**` | lwIP core (`stm32-mw-lwip`, auto-pulled and gitignored), `config/lwipopts.h`, `port/stm32h5/{ethernetif.c/.h, lan8742.c/.h, sys_arch.c, arch/cc.h, arch/sys_arch.h}`. `ethernetif.c` also starts SNTP and mDNS in the netif status callback. | all | **Delete the whole tree.** SNTP and mDNS start-up moves to the network task. |
| `application/dependencies/modbus/CMakeLists.txt` | `if(TARGET lwip_stack AND MODBUS_ENABLE_TCP)` → links lwip, defines `MODBUS_HAS_LWIP=1` (never used in sources) | CMake only | Remove the block and update the header comment. |
| `application/CMakeLists.txt` | `LWIP_DEPS_PATH`, links `lwip_stack`, bogus `src/nx_port` include, redundant `-DNX_INCLUDE_USER_DEFINE_FILE`, `CMAKE_ENABLE_*` options | CMake | See §5. |
| `application/bsp/stm/stm32h563/NonSecure/Core/{Src/main.c, Inc/main.h}` | `ethernetif_get_mac_addr()` (CubeMX USER CODE) | name only | Keep as is. An optional rename to `BSP_GetMacAddress` is a separate cosmetic task, because CubeMX regenerates this file. |
| `config/cppcheck_config.cmake`, `config/cpack_config.cmake`, `tools/format.py`, `tools/run_lizard.py`, `.gitignore` | lwIP path filters/excludes | paths | Remove the lwIP entries and add `application/bsp/stm/nx_port` exclusions where needed (vendor code). |
| Docs: `docs/*.md`, `plans/custom_modbus_library_architecture.md`, `plans/modbus_library_test_plan.md`, `README.md`, `project_requirements.md`, `tests/trigger_racecond.py` (comment) | Mention lwIP | text | Update wording in the final step. Historic debug logs may stay as is. |

### 1.3 Modbus TCP socket surface (what must be reproduced)

The custom library (`modbus_core.c`, `modbus_pdu.c`, `modbus_tcp.c`, …) operates on byte buffers only. It includes no network headers. The whole socket surface is in [`application/src/modbus_task.c`](application/src/modbus_task.c:337):

- Listener: create → bind `MODBUS_TCP_PORT` (502) → listen. Accept with a 1 s timeout so the watchdog can be refreshed. After an error, recreate after 5 s.
- One connection is served at a time, inline. The `s_connections[MODBUS_MAX_CONNECTIONS]` registry is used for abort-on-reset.
- Per connection: recv with a 1 s timeout. Copy the fragment chain into `s_rx_buffer`. Reassemble ADUs using the MBAP length (bytes 4..5, +6). Handle pipelined ADUs. Idle-close after `MODBUS_RECV_TIMEOUT_MS`. Send the response from `s_tx_buffer`.
- Socket options: keep-alive (3 s idle, 1 s interval, 3 probes), no-delay, abortive close at panic reset.

**Recommendation: native NetX API (option b), not the BSD shim (option a).**
- `nxd_bsd.c` is ~11 k lines. It needs `NXD_ENABLE_BSD`, its own packet/byte-pool sizing and `select()` emulation threads, and it still does not expose `TCP_KEEPIDLE` per socket or an abort primitive. That is more RAM and more failure modes for no gain.
- The existing code is already a sequential, blocking loop with timeouts, which is exactly the NetX `listen → accept → receive(wait) → send → disconnect → unaccept → relisten` model. The port is a near 1:1 rewrite of about 150 lines.
- `NX_PACKET` chains map directly onto the current pbuf-chain copy loop (`nx_packet_data_retrieve` copies the whole chain in one call).
- Everything is statically allocated (`NX_TCP_SOCKET` objects plus the shared packet pool). This matches the no-dynamic-memory rule.

API mapping:

| lwIP netconn | NetX Duo |
|---|---|
| `netconn_new(NETCONN_TCP)` + `netconn_bind` + `netconn_listen` | `nx_tcp_socket_create(&ip, &sock, ..., NX_IP_NORMAL, NX_FRAGMENT_OKAY, NX_IP_TIME_TO_LIVE, window, NX_NULL, disconnect_cb)` + `nx_tcp_server_socket_listen(&ip, 502, &sock, backlog, listen_cb)` |
| `netconn_accept` (1 s recv timeout) | `nx_tcp_server_socket_accept(&sock, TX_MS_TO_TICKS(1000))` → `NX_NOT_CONNECTED`/`NX_WAIT_ABORTED` on timeout. Refresh the watchdog and retry. |
| `netconn_recv` + pbuf walk | `nx_tcp_socket_receive(&sock, &pkt, TX_MS_TO_TICKS(1000))` → `NX_NO_PACKET` on timeout. `nx_packet_data_retrieve(pkt, buf, &len)` (check `nx_packet_length` against the buffer size first). `nx_packet_release(pkt)` |
| `netconn_write(..., NETCONN_COPY)` | `nx_packet_allocate(&pool, &pkt, NX_TCP_PACKET, wait)` + `nx_packet_data_append` + `nx_tcp_socket_send(&sock, pkt, wait)`. Release the packet only if the send fails. |
| `netconn_close` + `netconn_delete` | `nx_tcp_socket_disconnect(&sock, wait)` + `nx_tcp_server_socket_unaccept(&sock)` + `nx_tcp_server_socket_relisten(&ip, 502, &sock)` |
| `tcp_abort(pcb)` | `nx_tcp_socket_disconnect(&sock, NX_NO_WAIT)` |
| keep-alive `keep_idle/intvl/cnt` | `NX_ENABLE_TCP_KEEPALIVE`, `NX_TCP_KEEPALIVE_INITIAL=3`, `NX_TCP_KEEPALIVE_RETRY=1`, `NX_TCP_KEEPALIVE_RETRIES=3` (global, in seconds) |
| `tcp_nagle_disable` | Not needed. NetX sends immediately. |
| `lwip_stats.memp[MEMP_NETCONN]` | `nx_tcp_socket_info_get` / `nx_packet_pool_info_get` |

For `MODBUS_MAX_CONNECTIONS` concurrent clients, statically create N `NX_TCP_SOCKET`s, or keep today's one-at-a-time behaviour with a listen backlog. **(Open question Q4.)**

---

## 2. Target architecture

```mermaid
flowchart TD
    A[tx_application_define] --> B[nx_system_initialize]
    A --> C[create Network thread]
    C --> D[nx_packet_pool_create - static pool in eth_dma_mem]
    D --> E[nx_ip_create with nx_stm32_eth_driver]
    E --> F[nx_arp_enable / nx_icmp_enable / nx_udp_enable / nx_tcp_enable]
    F --> G{CMAKE_ENABLE_DHCP}
    G -- yes --> H[nx_dhcp_create + nx_dhcp_start]
    G -- no --> I[static IP from ip_specs.h + DEVADDR]
    H --> J[nx_ip_status_check NX_IP_ADDRESS_RESOLVED]
    I --> J
    J --> K[NetworkSync_SignalDhcpReady + SignalTcpReady]
    K --> L[start SNTP client and mDNS]
    K --> M[LCD IPv4 update]
    L --> N[link monitor loop every NX_ETH_CABLE_CONNECTION_CHECK_PERIOD]
    N -->|link down| O[nx_ip_driver_direct_command NX_LINK_DISABLE]
    N -->|link up| P[NX_LINK_ENABLE + nx_dhcp_reinitialize/start]
    K --> Q[Modbus task: native nx_tcp server :502]
    K --> R[Logging task: nx_udp syslog :514]
    K --> S[Echo server :7 - optional]
```

### 2.1 New and renamed modules

| New file | Purpose |
|---|---|
| `application/inc/nx_user.h` | NetX Duo configuration (§3.2). |
| `application/inc/network.h` / `application/src/network.c` | Owns all NetX objects. Public API: `Network_GetIp()`, `Network_GetPacketPool()`, `Network_GetIpv4String(char*, size)`, `Network_PrintStats()`, `Network_IsMemoryCritical()`. Contains the bring-up sequence, link monitor, DHCP, SNTP and mDNS start-up. |
| `application/src/network_task.c` (replaces `tcp_echo_task.c`) | `AppTask_TcpEchoThread` entry (keep the symbol name, or rename it together with `kAppThreadDefs` in `main.c` and `APPTASK_TCPECHO_*` in `app_tasks.h`). Calls `Network_Init()` / `Network_Run()`, then runs the optional echo server. |
| `application/bsp/stm/nx_port/CMakeLists.txt` | Builds the `nx_stm32_eth` static lib. |

### 2.2 Bring-up sequence (replaces `tcpip_init → netif_add → dhcp_start`)

1. `tx_application_define()` (in `main.c`): call `nx_system_initialize()` before creating the threads.
2. Network thread, before the init-done barrier:
   1. `nx_packet_pool_create(&g_nx_pool, "NX pool", NX_APP_PACKET_PAYLOAD, g_nx_pool_mem, sizeof(g_nx_pool_mem))`
   2. `nx_ip_create(&g_nx_ip, "NX IP", ip, mask, &g_nx_pool, nx_stm32_eth_driver, g_nx_ip_stack, sizeof(g_nx_ip_stack), NX_APP_IP_PRIORITY)`. With DHCP, ip and mask are `0`. Without DHCP, use `IP_ADDRESS(STATIC_IP_ADDR0..2, STATIC_IP_ADDR3_BASE + BSP_GetDeviceAddress())`. If no link is present, `_nx_driver_hardware_enable` / `NX_LINK_ENABLE` defers, so the call does not block forever. Verify this on hardware (risk R3).
   3. `nx_arp_enable(&g_nx_ip, g_nx_arp_cache, sizeof(g_nx_arp_cache))`, `nx_icmp_enable`, `nx_udp_enable`, `nx_tcp_enable`.
   4. Without DHCP: `nx_ip_gateway_address_set(&g_nx_ip, IP_ADDRESS(STATIC_GW_ADDR0..3))`.
   5. Register `nx_ip_link_status_change_notify_set` and `nx_ip_address_change_notify` (log + LCD update).
   6. Log the MAC (`nx_ip_interface_physical_address_get`) and the MTU.
3. Set `APPTASK_TCPECHO_TASK_EVENT_MASK` and wait for `APPTASK_ALL_TASK_EVENT_MASK` (unchanged barrier).
4. DHCP: `nx_dhcp_create(&g_dhcp, &g_nx_ip, "jerry")`, optionally `nx_dhcp_packet_pool_set`, then `nx_dhcp_start`. Loop on `nx_ip_status_check(&g_nx_ip, NX_IP_ADDRESS_RESOLVED, &st, TX_MS_TO_TICKS(1000))` and refresh the IWDG each iteration. This mirrors today's `NetworkSync_WaitForDhcpReady` loop.
5. `NetworkSync_SignalDhcpReady()`, then `NetworkSync_SignalTcpReady()`. Update the LCD via `Network_GetIpv4String`.
6. If `CMAKE_ENABLE_SNTP`: start SNTP (§2.4). If `CMAKE_ENABLE_MDNS`: start mDNS (§2.5).
7. Enter the link-monitor loop (§2.3). The echo server moves to its own small thread, or is dropped. **(Open question Q3.)**

### 2.3 Link monitoring

`nx_stm32_eth_driver.c` calls `nx_eth_phy_get_link_state()` only when the stack sends `NX_LINK_ENABLE` or `NX_LINK_GET_STATUS`. Nothing polls the PHY periodically. `NX_ETH_CABLE_CONNECTION_CHECK_PERIOD` (600 ticks) is defined in `nx_stm32_eth_config.h`, but the driver does not use it. ST's reference apps use it in an application "link thread". This loop replaces `vEthernetTask` + `ethernetif_check_link`:

```
every NX_ETH_CABLE_CONNECTION_CHECK_PERIOD:
  HAL_IWDG_Refresh
  nx_ip_interface_status_check(&ip, 0, NX_IP_LINK_ENABLED, &st, 10)
  if link was up and now down:
      nx_ip_driver_direct_command(&ip, NX_LINK_DISABLE, &st); log; LCD
  if link was down and now up (nx_ip_driver_direct_command(NX_LINK_GET_STATUS) == NX_TRUE):
      nx_ip_driver_direct_command(&ip, NX_LINK_ENABLE, &st)
      if DHCP: nx_dhcp_reinitialize + nx_dhcp_start
  every ~5 s: log packet-pool / IP stats (replaces lwip_stats.link print)
```

This runs in the network thread itself, so no extra thread is needed.

### 2.4 SNTP

- `nx_sntp_client_create(&g_sntp, &g_nx_ip, 0, &g_nx_pool, NX_NULL, NX_NULL, NX_NULL)`
- `nx_sntp_client_initialize_unicast(&g_sntp, hr->sntp_server_ip)`. The server comes from the same holding register as today and is already a host-order `ULONG`.
- `nx_sntp_client_set_time_update_notify(&g_sntp, sntp_cb)`. The callback converts NTP seconds to Unix (`sec - 2208988800UL`) and fractions to µs, then calls `BSP_RTC_SetUnixTimestamp(sec, us)`.
- `nx_sntp_client_run_unicast(&g_sntp)`.
- `nx_user.h` / compile defs: `NX_SNTP_CLIENT_UNICAST_POLL_INTERVAL` (default 3600 s, matches lwIP poll mode), `NX_SNTP_CLIENT_MIN_SERVER_STRATUM` (the default of 2 rejects stratum-1 servers. Set it to 1 if `tools/ntp_server.py` advertises stratum 1), and `NX_SNTP_CLIENT_IGNORE_MAX_ADJUST_STARTUP=NX_TRUE`.
- These `NX_SNTP_*` macros are read inside `nxd_sntp_client.c`, which is compiled in the `netxduo` target. They **must** therefore be in `nx_user.h`, not in app compile defs. The same rule applies to the DHCP and mDNS macros.

### 2.5 mDNS

NetX Duo **does** ship `addons/mdns/nxd_mdns.c`. It is already compiled. Plan:
- `nx_mdns_create(&g_mdns, &g_nx_ip, &g_nx_pool, prio, g_mdns_stack, sizeof, hostname, local_svc_buf, sizeof, peer_svc_buf, sizeof, NX_NULL)` with hostname = `App_GetModbusIdString()`. This matches the lwIP hostname.
- `nx_mdns_enable(&g_mdns, 0)`, then `nx_mdns_service_add(&g_mdns, hostname, "_modbus._tcp", NX_NULL, NX_NULL, 120, 0, 0, 502, NX_TRUE, 0)`.
- Requires IGMP/multicast, which NetX has by default (`NX_MAX_MULTICAST_GROUPS` ≥ 1). The driver supports `NX_LINK_MULTICAST_JOIN`. Set `NX_MDNS_DISABLE_SERVER`/`NX_MDNS_DISABLE_CLIENT` options in `nx_user.h` to cut size: responder (server) only, client off.
- Fallback if size or behaviour is a problem: set `CMAKE_ENABLE_MDNS=OFF` by default and document the change. **(Open question Q2.)**

### 2.6 Syslog (`logging_task.c`)

- `Logging_UdpSendInit()`: `nx_udp_socket_create(Network_GetIp(), &g_syslog_sock, "syslog", NX_IP_NORMAL, NX_FRAGMENT_OKAY, NX_IP_TIME_TO_LIVE, 4)` + `nx_udp_socket_bind(&g_syslog_sock, NX_ANY_PORT, TX_WAIT_FOREVER)`. Store the destination `ULONG` (`hr->sntp_server_ip`, same as today).
- `Logging_UdpSendString()`: `nx_packet_allocate(pool, &p, NX_UDP_PACKET, NX_NO_WAIT)`, `nx_packet_data_append(p, msg, len, pool, NX_NO_WAIT)`, `nx_udp_socket_send(&sock, p, dest, 514)`. Release the packet only on a send error. Use `NX_NO_WAIT` so logging never starves Modbus of packets.
- The FreeRTOS `MessageBuffer` queue is outside this migration. The ThreadX FreeRTOS compatibility layer might not implement message/stream buffers. **(Open question Q5.)** If it does not, replace the queue with a `TX_QUEUE` of fixed-size slots.

### 2.7 NetworkSync facade

Keep `NetworkSync_Init/SignalTcpReady/WaitForTcpReady/SignalDhcpReady/WaitForDhcpReady` and re-implement them with `tx_event_flags_create/set/get` (1 s wait, no clear). The return type changes from `BaseType_t` to `bool`, and the three callers are updated. Callers do not touch NetX objects. The one place that owns the IP instance decides when the network is "ready". This is simpler than spreading `nx_ip_status_check` calls around.

---

## 3. Static resource sizing

### 3.1 Sizing table (all static, `uint8_t`/`ULONG` arrays, no byte-pool allocation)

Inputs: `ETH_RX_DESC_CNT = 8`, `ETH_TX_DESC_CNT = 8`, `NX_DRIVER_TX_RELEASE_THRESHOLD = 1` (default; must be < packets in pool and ≤ TX descriptors), `RxBuffLen = 1524`, MTU 1500.

| Resource | Size | Rationale |
|---|---|---|
| Packet payload `NX_APP_PACKET_PAYLOAD` | **1536 B** | ≥ `RxBuffLen` (1524) + 4-byte alignment margin. ST reference value. |
| Per-packet footprint | `1536 + sizeof(NX_PACKET)` (≈ 56–64 B) + `NX_PACKET_ALIGNMENT` padding ≈ **1600 B** | Compute it with `(NX_APP_PACKET_PAYLOAD + sizeof(NX_PACKET))` in code. Do not hardcode it. |
| Packet count | **24** | 8 RX descriptors always armed, up to 8 TX in flight, 2 Modbus (rx + tx), 2 syslog, 1 SNTP, 2 mDNS, 1 DHCP. Margin ≈ 0. Use 24 as the minimum and **32** if RAM allows. |
| Packet pool memory `g_nx_pool_mem` | 24 × 1600 ≈ **38.4 KB** (32 → 51.2 KB) | Place it in `.NetXPoolSection` inside `.eth_dma_mem`, because the driver DMAs straight into pool packets (zero copy). **Increase the MPU region in `bsp.c` from 32 KB to 64 KB** to cover descriptors plus pool. H563 internal SRAM has no D-cache, so non-cacheable is a safety margin, not a strict requirement. Total RAM is 320 KB. |
| IP thread stack | **2048 B**, priority 1–2 (above Modbus and logging) | NetX IP helper thread (deferred driver processing, timers). |
| ARP cache | **1024 B** (≈ 18 entries @ `sizeof(NX_ARP)` ≈ 52 B) | Small LAN. |
| TCP sockets | Modbus listener/connection ×1 (or ×`MODBUS_MAX_CONNECTIONS`), echo ×1 | `NX_TCP_SOCKET` objects are static structs. RX window 2920 B (2×MSS) for Modbus, since ADUs are ≤ 260 B. |
| UDP sockets | syslog ×1 (DHCP, SNTP and mDNS own theirs internally) | `NX_UDP_SOCKET` static. |
| DHCP client `NX_DHCP` | struct contains its own thread stack `NX_DHCP_THREAD_STACK_SIZE` (default 4096) | Reduce it to **2048** in `nx_user.h` after measuring with ThreadX stack checking (already enabled: `TX_ENABLE_STACK_CHECKING`). |
| SNTP client `NX_SNTP_CLIENT` | thread stack in struct, `NX_SNTP_CLIENT_THREAD_STACK_SIZE` default 2048 | Keep 2048. Measure. |
| mDNS | caller-supplied stack **2048 B**, local service buffer **1024 B**, peer cache buffer **1024 B** | Responder-only. |
| Network task stack | **2048 B** (currently 1 KB default from `APPTASK_BYTE_POOL_SIZE`) | It now runs NetX API calls plus logging (`LOG_*` uses ~`LOG_MAX_MSG_LEN` on stack). The `kAppThreadDefs` mechanism gives every thread `APPTASK_DEFAULT_THREAD_STACK_SIZE` from a 10 KB pool. Add a per-thread stack size field, or allocate this stack statically. |
| Modbus task stack | 2048 B (review) | `s_rx_buffer`/`s_tx_buffer` are static, so the stack size is unchanged. Re-measure. |
| BSD shim | **0** | Not used. |
| Estimated total | ≈ 38–51 KB pool + ~14 KB stacks/objects ≈ **55–68 KB** | lwIP today: `PBUF_POOL_SIZE 48 × 296` + `MEM_SIZE` heap + 512-word tasks. The NetX total is larger because it uses full-MTU packets but is fully static. |

### 3.2 `application/inc/nx_user.h` contents

```c
#define NX_DISABLE_IPV6                         /* IPv4 only, matches lwIP LWIP_IPV6=0 */
#define NX_MAX_PHYSICAL_INTERFACES        1
#define NX_DISABLE_LOOPBACK_INTERFACE           /* optional, saves RAM */
#define NX_ENABLE_INTERFACE_CAPABILITY          /* REQUIRED: driver advertises HW checksum offload */
#define NX_DISABLE_INCLUDE_SOURCE_CODE          /* (if present) */
#define NX_PACKET_HEADER_PAD                    /* align payload for ETH DMA */
#define NX_PACKET_HEADER_PAD_SIZE         1
#define NX_ENABLE_TCP_KEEPALIVE
#define NX_TCP_KEEPALIVE_INITIAL          3     /* s, matches lwIP keep_idle 3000 ms */
#define NX_TCP_KEEPALIVE_RETRY            1     /* s */
#define NX_TCP_KEEPALIVE_RETRIES          3
#define NX_TCP_ACK_EVERY_N_PACKETS        1     /* low-latency Modbus replies */
#define NX_ARP_EXPIRATION_RATE            600
#define NX_DHCP_THREAD_STACK_SIZE         2048
#define NX_DHCP_ENABLE_BOOTP              /* no — leave undefined */
#define NX_SNTP_CLIENT_MIN_SERVER_STRATUM 1
#define NX_SNTP_CLIENT_UNICAST_POLL_INTERVAL 3600
#define NX_MDNS_DISABLE_CLIENT                  /* responder only */
#define NX_MDNS_DISABLE_IPV6
/* Debug builds only (wrap in #ifdef DEBUG if desired):
   leave NX_DISABLE_ERROR_CHECKING undefined so nxe_* checks are active */
```

Each macro must be checked against the fetched `nx_api.h` / addon headers (the `master` tag moves). Remove any macro that is unknown to the current version. Pinning `FCD_netxduo` to a release tag instead of `master` is recommended (risk R5).

---

## 4. File-by-file disposition

| Path | Action | Notes |
|---|---|---|
| `application/dependencies/lwip/` (entire tree: `CMakeLists.txt`, `config/lwipopts.h`, `port/**`, `stm32-mw-lwip/`) | **DELETE** | `stm32-mw-lwip` is gitignored. Remove it from disk as well. |
| `application/bsp/stm/nx_port/nx_stm32_eth_driver.c/.h` | **KEEP → BUILD** | Add to `nx_stm32_eth` lib. It may need warning fixes for `-Werror`. Prefer per-target `-Wno-*` over editing vendor code. |
| `application/bsp/stm/nx_port/nx_stm32_eth_config.h` | **MODIFY (minor)** | Keep `NX_DRIVER_ETH_HW_IP_INIT` undefined (`BSP_Init()` already calls `MX_ETH_Init()`). Optionally add `#define NX_DRIVER_TX_RELEASE_THRESHOLD` overrides. |
| `application/bsp/stm/nx_port/nx_stm32_phy_driver.h`, `lan8742/nx_stm32_phy_driver.c` | **KEEP → BUILD** | Uses `application/bsp/lan8742/lan8742.c`. |
| `application/bsp/stm/nx_port/CMakeLists.txt` | **NEW** | §5.2 |
| `application/bsp/lan8742/*` | KEEP | Single PHY driver. |
| `application/bsp/stm/bsp.c` | **MODIFY** | Increase the MPU region size to 64 KB (or derive it from a `__eth_dma_end` linker symbol). |
| `application/bsp/stm/stm32h563/NonSecure/STM32H563xx_FLASH_ns.ld` (+ `_RAM_ns.ld`) | **MODIFY** | Add `*(.NetXPoolSection)` to `.eth_dma_mem`. Add an `ASSERT(__eth_dma_end - __eth_dma_start <= 64K)`. |
| `application/bsp/stm/stm32h563/NonSecure/Core/Src/main.c` / `Inc/main.h` | KEEP | `ethernetif_get_mac_addr` stays (CubeMX USER CODE). |
| `application/bsp/CMakeLists.txt` | **MODIFY** | `add_subdirectory(${BSP_DIR}/stm/nx_port)` and export `nx_stm32_eth`. |
| `application/CMakeLists.txt` | **MODIFY** | §5.1 |
| `config/threadx_config.cmake` | **MODIFY** | Add `set(NX_USER_FILE ".../inc/nx_user.h" CACHE FILEPATH "" FORCE)` and `set(NXD_ENABLE_BSD OFF CACHE BOOL "" FORCE)`. |
| `application/inc/nx_user.h` | **NEW** | §3.2 |
| `application/inc/network.h`, `application/src/network.c` | **NEW** | §2 |
| `application/src/tcp_echo_task.c` | **REPLACE** → `network_task.c` | |
| `application/inc/tcp_echo_task.h` | **DELETE / REPLACE** | Move any needed declarations to `network.h`. |
| `application/src/modbus_task.c` | **MODIFY (major)** | Native NetX TCP server (§1.3). |
| `application/src/logging_task.c` | **MODIFY** | NetX UDP (§2.6). |
| `application/src/main.c` | **MODIFY** | Remove the lwIP includes and stats. Add `nx_system_initialize()`. Optionally add per-thread stack sizes. |
| `application/src/monitor_task.c` | **MODIFY** | NetX stats. |
| `application/src/network_sync.c`, `application/inc/network_sync.h` | **MODIFY** | ThreadX event flags. |
| `application/inc/ip_specs.h` | KEEP | |
| `application/src/rtc_manager.c` | KEEP | `BSP_RTC_SetUnixTimestamp` reused. |
| `application/src/fota_task.c` | KEEP | No network code. |
| `application/src/logging_port.c` | KEEP | |
| `application/src/modbus_device_callbacks.c` | KEEP (optional: SNTP restart on `sntp_commit`) | |
| `application/dependencies/modbus/CMakeLists.txt` | **MODIFY** | Remove the `lwip_stack` block and comment. |
| `config/cppcheck_config.cmake`, `config/cpack_config.cmake`, `tools/format.py`, `tools/run_lizard.py`, `.gitignore` | **MODIFY** | Drop lwIP paths. Exclude `application/bsp/stm/nx_port` (vendor) from format/lizard/MISRA, or decide to include it. |
| Docs (`README.md`, `project_requirements.md`, `plans/custom_modbus_library_architecture.md`, `plans/modbus_library_test_plan.md`, `docs/stm32h5_ethernet_dma_explained.md`) | **MODIFY** | lwIP → NetX Duo wording. Historic debug logs stay as they are. |
| `refs/um1713-…lwip…` | KEEP or DELETE (user choice) | Reference material only. |
| `tests/integration/*` | KEEP | Black-box Modbus TCP tests. They are the regression suite for this migration. |

---

## 5. CMake integration

### 5.1 `application/CMakeLists.txt`

1. Delete `set(LWIP_DEPS_PATH ...)` (line ~93).
2. Delete the stale comment block at lines ~159-164 ("NOT linked into jerry_app yet …").
3. Fix the missing targets (Q1): add `add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/dependencies/modbus)` and `add_subdirectory(.../dependencies/adc_filter)`, unless they are added somewhere not found in this audit.
4. `target_include_directories(jerry_app ...)`: **remove `src/nx_port`**. The nx_port include dir comes PUBLIC from the `nx_stm32_eth` target.
5. `target_link_libraries(jerry_app ...)`: remove `lwip_stack`. Add `nx_stm32_eth`. Keep `azrtos::threadx` and `netxduo` (consider the `azrtos::netxduo` alias). Keep whole-archive only for libraries that override weak HAL callbacks. `nx_stm32_eth` overrides weak `HAL_ETH_*Callback`s, so it **must be inside `--whole-archive`** or linked as an OBJECT library.
6. `target_compile_options`: remove `-DNX_INCLUDE_USER_DEFINE_FILE`, which the `netxduo` target provides PUBLIC.
7. Keep the `CMAKE_ENABLE_DHCP/SNTP/MDNS/SYSLOG` options. They now gate NetX code paths in `network.c` and `logging_task.c`. Update the option help strings.
8. Transition only: add `set(JERRY_NET_STACK "LWIP" CACHE STRING "LWIP|NETX")`. Each value selects its own sources, libraries and compile defines (`JERRY_NET_NETX=1`). Delete it in Step 7.

### 5.2 `application/bsp/stm/nx_port/CMakeLists.txt` (new)

```cmake
add_library(nx_stm32_eth STATIC
    ${CMAKE_CURRENT_SOURCE_DIR}/nx_stm32_eth_driver.c
    ${CMAKE_CURRENT_SOURCE_DIR}/lan8742/nx_stm32_phy_driver.c
)
target_include_directories(nx_stm32_eth PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(nx_stm32_eth PUBLIC netxduo stm32h563_bsp)
target_include_directories(nx_stm32_eth PRIVATE ${BSP_DIR}/lan8742)
target_compile_options(nx_stm32_eth PRIVATE
    -Wall -Wextra -Werror -Wno-unused-parameter $<$<CONFIG:Debug>:-gdwarf-4>)
```

`lan8742.c` stays in `APP_SOURCES` as today, or moves into this lib. Pick one, so it is not compiled twice.

### 5.3 `config/threadx_config.cmake`

```cmake
set(NX_USER_FILE "${CMAKE_CURRENT_SOURCE_DIR}/inc/nx_user.h" CACHE FILEPATH "" FORCE)
set(NXD_ENABLE_BSD OFF CACHE BOOL "" FORCE)
```

`CMAKE_CURRENT_SOURCE_DIR` is `application/` at include time, which matches the existing `TX_USER_FILE`. After this change a full reconfigure is required (`tools/build.py clean --profile debug`), because `configure_file` copied the sample into the build tree.

### 5.4 Top-level `CMakeLists.txt`

No lwIP references. No change.

---

## 6. Implementation order (each step builds, flashes and is testable)

The original hypothesis ("NetX side-by-side with lwIP sockets") is **not feasible**, because only one stack can own the HAL ETH callbacks and the ETH DMA. The steps below use a CMake switch so the tree stays buildable throughout.

| Step | Deliverable | Build/Test gate |
|---|---|---|
| **0. Baseline** | Resolve Q1: make `modbus_stack`, `adc_filter` and `lwip_stack` real targets, or confirm how they are built today. Clean build of the current lwIP firmware. Run `tests/integration` as the baseline. | `uv run python tools/build.py` green. pytest baseline recorded. |
| **1. NetX config plumbing** | Add `application/inc/nx_user.h` and set `NX_USER_FILE` / `NXD_ENABLE_BSD`. Add `bsp/stm/nx_port/CMakeLists.txt` (target defined, **not linked** yet). Remove the bogus `src/nx_port` include and the redundant define. Add the `JERRY_NET_STACK` option (default `LWIP`). | Debug + release builds green with `LWIP`. `nx_stm32_eth` compiles with `-Werror`. |
| **2. NetX core bring-up (NETX profile)** | `network.c/.h` and `network_task.c` (pool, IP, ARP/ICMP/UDP/TCP, DHCP + static fallback, link monitor, LCD IP, `NetworkSync` on tx_event_flags). Linker section + MPU 64 KB. Under `NETX`: exclude `lwip_stack`, `tcp_echo_task.c`, `modbus_task.c` networking and syslog by stubbing them with `#if JERRY_NET_NETX`, and link `nx_stm32_eth`. Add an echo server on port 7 for smoke testing. | NETX build green. On hardware: DHCP lease, ping, echo on :7, cable unplug/replug recovers, static-IP build (`CMAKE_ENABLE_DHCP=OFF`) works. |
| **3. Modbus TCP on NetX** | Port `modbus_tcp_server_thread` / `modbus_handle_connection` / `App_ModbusThread_AbortAllConnections` to native NetX. Keep-alive through `nx_user.h`. | `pytest tests/integration` (connection, robustness, performance) passes on NETX. Compare against the Step 0 baseline. |
| **4. Syslog on NetX** | `logging_task.c` NetX UDP. Resolve Q5 (MessageBuffer under the compat layer). | Syslog messages arrive at the host (port 514) with `CMAKE_ENABLE_SYSLOG=ON`. |
| **5. SNTP on NetX** | SNTP client in `network.c`, callback → `BSP_RTC_SetUnixTimestamp`. Optional: restart on the `sntp_commit` coil. | RTC is set from `tools/ntp_server.py`. Log timestamps switch to ISO-8601. |
| **6. mDNS on NetX** (or remove) | `nx_mdns_*` responder with `_modbus._tcp:502`, gated by `CMAKE_ENABLE_MDNS`. | `avahi-browse -r _modbus._tcp` / `dns-sd -B _modbus._tcp` shows the device. |
| **7. Remove lwIP** | Make NETX the only path. Delete the `JERRY_NET_STACK` option and every `#if` branch. Delete `application/dependencies/lwip/`, `tcp_echo_task.c/.h` and the lwIP stats in `main.c`/`monitor_task.c` (replaced by NetX stats). Delete the modbus CMake lwIP block. Clean the tool/config path lists and `.gitignore`. | Clean configure from scratch. Debug + release green. `tools/build.py lint` and `format` clean. `grep -ri lwip application/ config/ tools/` returns nothing. |
| **8. Final validation & docs** | Measure stacks (ThreadX stack checking / `print_task_stack_usage`), tune the pool count, run the full pytest suite, run a soak test with `tests/trigger_racecond.py`, update the README/docs. | All integration tests pass. No `empty_pool_requests` growth over the soak. Stack high-water < 80 %. |

If the user prefers no transitional switch, merge Steps 2–4 and 7 into one large change. The build is then broken only within that single change. This is not recommended.

---

## 7. Risks

| # | Risk | Mitigation |
|---|---|---|
| R1 | The current tree may not link (`-llwip_stack`, `-lmodbus_stack`, `-ladc_filter` are not targets). | Step 0 fixes it first. |
| R2 | Vendor nx_port code fails `-Werror -Wextra`. | Per-target `-Wno-*`. Do not edit vendor code unless needed. |
| R3 | `nx_ip_create` / `NX_LINK_ENABLE` blocks while the cable is unplugged (`PHY_LINK_TIMEOUT` 5000 ms in the driver). | Refresh the IWDG around init. Verify the IWDG period exceeds 5 s, or start with the link disabled and let the link monitor enable it. |
| R4 | The packet pool must be DMA-reachable and correctly aligned. With `NX_PACKET_HEADER_PAD`, the payload must satisfy the HAL ETH buffer alignment. | Linker section in `.eth_dma_mem`, MPU 64 KB, test with sustained Modbus traffic. |
| R5 | `FCD_netxduo` tracks `master`, so `nx_user.h` macro names can drift. | Pin to a release tag, for example `v6.4.x_rel`, matching ThreadX `v6.5.2.202603_rel`. |
| R6 | ThreadX FreeRTOS compat layer gaps (MessageBuffer, `xPortIsInsideInterrupt`). | Q5. Convert `logging_task.c` to `TX_QUEUE` if needed. |
| R7 | `libnetxduo.a` compiles every addon. Flash grows, but `--gc-sections` drops unused code. The `--whole-archive` on `netxduo` in `jerry_app` defeats that. | Remove `netxduo` and `azrtos::threadx` from `--whole-archive`. Only libraries overriding weak symbols need it. |
| R8 | The SNTP stratum filter rejects the local test server. | `NX_SNTP_CLIENT_MIN_SERVER_STRATUM 1`. |

---

## 8. Open questions for the user

- **Q1.** `lwip_stack`, `modbus_stack` and `adc_filter` are linked by name, but no `add_subdirectory` was found for them. How are they built today: a missing commit, prebuilt archives, or a known-broken build? Step 0 depends on the answer.
- **Q2.** mDNS: keep it, using NetX `nxd_mdns` (recommended, it is already available), or drop it and default `CMAKE_ENABLE_MDNS=OFF`?
- **Q3.** TCP echo server on port 7: keep it as a diagnostic, or drop it? The thread could also be renamed from `TcpEcho` to `Network`, which affects `app_tasks.h` event IDs and `kAppThreadDefs`.
- **Q4.** Modbus: keep one client at a time (current behaviour), or serve `MODBUS_MAX_CONNECTIONS` concurrent clients with N static NetX sockets?
- **Q5.** Does the ThreadX FreeRTOS compat layer in use provide `xMessageBufferCreateStatic`/`xMessageBufferSend[FromISR]`? If not, convert syslog to `TX_QUEUE` as part of Step 4.
- **Q6.** Pool size: 24 packets (~38 KB) or 32 packets (~51 KB)? 320 KB NS RAM is available. What is the current RAM headroom?
- **Q7.** Should `application/bsp/stm/nx_port` be in scope for clang-format / cppcheck / lizard (it is vendor code), or excluded like the HAL drivers?
