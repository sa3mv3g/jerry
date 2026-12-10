/*
 * Copyright (c) 2026
 * All rights reserved.
 *
 * NetX Duo user configuration for the Jerry firmware.
 *
 * This file is pulled into the NetX Duo build when NX_INCLUDE_USER_DEFINE_FILE
 * is defined (see application/CMakeLists.txt). Every macro here overrides the
 * matching default in the NetX Duo headers.
 */

#ifndef NX_USER_H
#define NX_USER_H

/* ========================================================================== */
/*                 TCP keep-alive                                             */
/* ========================================================================== */

/* Enable the per-socket TCP keep-alive timer. Without this define, the
 * keep-alive timing macros below are ignored and the Modbus client that goes
 * silent is never detected. */
#define NX_ENABLE_TCP_KEEPALIVE

/* Seconds of idle time on a connection before the first keep-alive probe.
 * Migration plan: 3 s. NetX default is 7200 s (2 hours), which is far too
 * long for a Modbus master to notice a dead link. */
#define NX_TCP_KEEPALIVE_INITIAL (3U)

/* Seconds between keep-alive probes after the first one has gone unanswered.
 * Migration plan: 1 s. NetX default is 75 s. */
#define NX_TCP_KEEPALIVE_RETRY (1U)

/* Number of unanswered probes before the connection is declared dead.
 * Migration plan: 3 retries. NetX default is 10. */
#define NX_TCP_KEEPALIVE_RETRIES (3U)

/* ========================================================================== */
/*                 DHCP client                                                */
/* ========================================================================== */

#define NX_DHCP_THREAD_STACK_SIZE (2048U)
#define NX_DHCP_THREAD_PRIORITY   (4U)

/* ========================================================================== */
/*                 Packet alignment                                           */
/* ========================================================================== */

/* Force 4-byte alignment */
#define NX_PACKET_ALIGNMENT 4

/* ========================================================================== */
/*                 SNTP client                                                */
/* ========================================================================== */

/* Accept stratum 1 servers; tools/ntp_server.py advertises stratum 1. */
#define NX_SNTP_CLIENT_MIN_SERVER_STRATUM (1)
#define NX_SNTP_CLIENT_THREAD_PRIORITY    (5U)

/* Unicast poll interval in seconds (matches the old lwIP poll mode). */
#define NX_SNTP_CLIENT_UNICAST_POLL_INTERVAL (3600)

/* Accept the server time at startup even if the offset exceeds the limit. */
#define NX_SNTP_CLIENT_IGNORE_MAX_ADJUST_STARTUP NX_TRUE

/* ========================================================================== */
/*                 mDNS responder                                             */
/* ========================================================================== */

/* Responder only. The mDNS client is not used. */
#define NX_MDNS_DISABLE_CLIENT

#endif /* NX_USER_H */
