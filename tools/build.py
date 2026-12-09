#!/usr/bin/env python3
# Copyright (c) 2026
# All rights reserved.
# ruff: noqa: S324  # MD5 is used for file integrity, not cryptographic security
"""
Jerry Firmware Build Script
============================
A cross-platform build orchestrator that wraps CMake + Ninja.
This is the single source of truth for build configuration.

Usage:
    uv run python tools/build.py [COMMAND] [OPTIONS]

Commands:
    configure   Run CMake configure only
    build       Configure (if needed) + build jerry_app  [default]
    clean       Remove build directory for the selected vendor/profile
    clean-all   Remove all build directories
    flash       Flash firmware to device
    rtt         Stream SEGGER RTT logs from the target to a file (+ stdout)
    lint        Run all static analysis tools
    format      Run clang-format on C/C++ and Python sources
    package     Build + create CPack ZIP package

Examples:
    uv run python tools/build.py
    uv run python tools/build.py --vendor stm --profile release
    uv run python tools/build.py --profile debug --enable-i2c-scan
    uv run python tools/build.py clean --profile release
    uv run python tools/build.py flash --profile release
    uv run python tools/build.py rtt --sn 000B00204142501220353451 --duration 10
    uv run python tools/build.py lint
"""

import argparse
import codecs
import hashlib
import os
import re
import shutil
import socket
import subprocess
import sys
import threading
import time
from dataclasses import dataclass
from pathlib import Path

# =============================================================================
# Constants
# =============================================================================

# Map user-friendly lowercase profile names to CMake build type conventions.
# This is the authoritative mapping — the single source of truth for profile names.
PROFILE_MAP: dict[str, str] = {
    "debug": "Debug",
    "release": "Release",
    "relwithdebinfo": "RelWithDebInfo",
    "minsizerel": "MinSizeRel",
}

# Supported vendors. Adding a new vendor requires:
#   1. Adding it here
#   2. Adding an elseif branch in application/bsp/toolchain.cmake
SUPPORTED_VENDORS: list[str] = ["stm"]

# Default CMake option values. These are the project defaults and are passed
# explicitly so the build is fully reproducible without relying on CMake defaults.
CMAKE_DEFAULTS: dict[str, str] = {
    "CPPCHECK_USE_ADDONS": "OFF",
    "CMAKE_ENABLE_I2C_DEVICE_SCAN": "OFF",
    "MODBUS_ENABLE_RTU": "ON",
    "MODBUS_ENABLE_ASCII": "ON",
    "MODBUS_ENABLE_TCP": "ON",
}

# Root of the project (parent of tools/)
PROJECT_ROOT: Path = Path(__file__).resolve().parent.parent

# Toolchain file path (relative to project root)
TOOLCHAIN_FILE: str = "application/bsp/toolchain.cmake"


# =============================================================================
# Helpers
# =============================================================================


def build_dir(vendor: str, profile: str) -> Path:
    """Return the build directory path for a given vendor and profile."""
    cmake_profile = PROFILE_MAP[profile]
    return PROJECT_ROOT / "build" / f"{vendor}-{cmake_profile}"


def run(cmd: list[str], cwd: Path | None = None) -> int:
    """Run a command, streaming output. Returns exit code."""
    cwd = cwd or PROJECT_ROOT
    print(f"\n[build.py] Running: {' '.join(str(c) for c in cmd)}")
    print(f"[build.py] Working dir: {cwd}\n")
    result = subprocess.run(cmd, cwd=cwd, check=False)
    return result.returncode


def cmake_configure(
    vendor: str,
    profile: str,
    extra_cmake_args: list[str],
    force: bool = False,
) -> int:
    """
    Run CMake configure step.

    Skips configure if CMakeCache.txt already exists and force=False.
    """
    bdir = build_dir(vendor, profile)
    cmake_cache = bdir / "CMakeCache.txt"

    if cmake_cache.exists() and not force:
        print(f"[build.py] CMakeCache.txt exists at {bdir}, skipping configure.")
        print("[build.py] Use --reconfigure to force re-configure.")
        return 0

    cmake_profile = PROFILE_MAP[profile]

    cmd: list[str] = [
        "cmake",
        "-S",
        str(PROJECT_ROOT),
        "-B",
        str(bdir),
        "-G",
        "Ninja",
        f"-DCMAKE_TOOLCHAIN_FILE={TOOLCHAIN_FILE}",
        f"-DVENDOR={vendor}",
        f"-DCMAKE_BUILD_TYPE={cmake_profile}",
    ]

    # Append all default options explicitly for reproducibility
    for key, value in CMAKE_DEFAULTS.items():
        cmd.append(f"-D{key}={value}")

    # Append any extra user-provided -D flags
    cmd.extend(extra_cmake_args)

    return run(cmd)


def cmake_build(vendor: str, profile: str, target: str = "jerry_app") -> int:
    """Run CMake build step."""
    bdir = build_dir(vendor, profile)
    cmd: list[str] = [
        "cmake",
        "--build",
        str(bdir),
        "--target",
        target,
    ]
    return run(cmd)


# =============================================================================
# Command Implementations
# =============================================================================


def _version_args_provided(args: argparse.Namespace) -> bool:
    """Return True if any --version-* argument was explicitly provided.

    When version args are provided, CMake must be re-configured so the new
    APP_VERSION_* cache values are written and picked up by CPack and gen_version.py.
    """
    return any(
        getattr(args, attr, None) is not None
        for attr in ("version_major", "version_minor", "version_patch")
    )


def cmd_configure(args: argparse.Namespace) -> int:
    """Run CMake configure step only, without building."""
    extra = _collect_extra_cmake_args(args)
    return cmake_configure(
        args.vendor,
        args.profile,
        extra,
        force=args.reconfigure or _version_args_provided(args),
    )


def cmd_build(args: argparse.Namespace) -> int:
    """
    Build the firmware.

    For Release profile, the following additional steps run automatically:
      PRE-BUILD:
        1. clang-format  — enforces code style before compiling
      POST-BUILD:
        2. cppcheck (MISRA) — static analysis with MISRA C:2012 addon
        3. lizard           — cyclomatic complexity and code metrics
    """
    is_release = args.profile == "release"

    extra = _collect_extra_cmake_args(args)

    # For Release builds, MISRA checking is mandatory.
    # Force CPPCHECK_USE_ADDONS=ON at configure time so the cppcheck CMake
    # target includes the MISRA addon.
    if is_release and "-DCPPCHECK_USE_ADDONS=ON" not in extra:
        extra.append("-DCPPCHECK_USE_ADDONS=ON")

    rc = cmake_configure(
        args.vendor,
        args.profile,
        extra,
        force=args.reconfigure or _version_args_provided(args),
    )
    if rc != 0:
        return rc

    # -------------------------------------------------------------------------
    # PRE-BUILD step (Release only): enforce clang-format
    # -------------------------------------------------------------------------
    if is_release:
        print("\n[build.py] === PRE-BUILD: Running clang-format (Release) ===")
        rc = cmake_build(args.vendor, args.profile, target="format")
        if rc != 0:
            print(
                "[build.py] ERROR: clang-format failed. "
                "Fix formatting issues before Release build."
            )
            return rc

    # -------------------------------------------------------------------------
    # Main firmware build
    # -------------------------------------------------------------------------
    rc = cmake_build(args.vendor, args.profile)
    if rc != 0:
        return rc

    # -------------------------------------------------------------------------
    # POST-BUILD steps (Release only): MISRA cppcheck + Lizard
    # -------------------------------------------------------------------------
    if is_release:
        print("\n[build.py] === POST-BUILD: Running MISRA cppcheck (Release) ===")
        rc_cppcheck = cmake_build(args.vendor, args.profile, target="cppcheck")
        if rc_cppcheck != 0:
            print(
                "[build.py] WARNING: cppcheck/MISRA reported issues. "
                "See report for details."
            )
            # Non-fatal by default: analysis continues to lizard.
            # To make MISRA failures abort the build, change to: return rc_cppcheck

        print(
            "\n[build.py] === POST-BUILD: Running Lizard complexity analysis (Release) ==="
        )
        rc_lizard = cmake_build(args.vendor, args.profile, target="lizard")
        if rc_lizard != 0:
            print(
                "[build.py] WARNING: Lizard reported complexity issues. "
                "See report for details."
            )
            # Non-fatal by default.
            # To make Lizard failures abort the build, change to: return rc_lizard

    return 0


def cmd_clean(args: argparse.Namespace) -> int:
    """Remove the build directory for the selected vendor and profile."""
    bdir = build_dir(args.vendor, args.profile)
    if bdir.exists():
        print(f"[build.py] Removing {bdir}")
        shutil.rmtree(bdir)
    else:
        print(f"[build.py] Nothing to clean: {bdir} does not exist.")
    return 0


def cmd_clean_all(_args: argparse.Namespace) -> int:
    """Remove all build directories under build/."""
    build_root = PROJECT_ROOT / "build"
    if build_root.exists():
        print(f"[build.py] Removing {build_root}")
        shutil.rmtree(build_root)
    else:
        print("[build.py] Nothing to clean: build/ does not exist.")
    return 0


def cmd_flash(args: argparse.Namespace) -> int:
    """Flash firmware to the target device using tools/flash_nucleo.py."""
    bdir = build_dir(args.vendor, args.profile)
    flash_script = PROJECT_ROOT / "tools" / "flash_nucleo.py"
    cmd: list[str] = [
        sys.executable,
        str(flash_script),
        "--build-dir",
        str(bdir),
        "-f",
    ]
    if args.serial_number:
        cmd.extend(["--sn", args.serial_number])
    return run(cmd)


def cmd_lint(args: argparse.Namespace) -> int:
    """Run all static analysis tools (cppcheck, lizard, pylint, ruff)."""
    extra = _collect_extra_cmake_args(args)
    rc = cmake_configure(args.vendor, args.profile, extra, force=args.reconfigure)
    if rc != 0:
        return rc
    return cmake_build(args.vendor, args.profile, target="lint")


def cmd_format(args: argparse.Namespace) -> int:
    """Run clang-format on all C/C++ and Python sources."""
    extra = _collect_extra_cmake_args(args)
    rc = cmake_configure(args.vendor, args.profile, extra, force=args.reconfigure)
    if rc != 0:
        return rc
    return cmake_build(args.vendor, args.profile, target="format")


def _generate_md5(zip_path: Path) -> Path:
    """Compute MD5 of zip_path and write a <name>.md5 sidecar file.

    The sidecar file contains a single line in the standard md5sum format:
        <hex_digest>  <filename>

    Args:
        zip_path: Path to the ZIP file to checksum.

    Returns:
        Path to the generated .md5 sidecar file.
    """
    md5 = hashlib.md5()  # noqa: S324
    with open(zip_path, "rb") as f:
        for chunk in iter(lambda: f.read(65536), b""):
            md5.update(chunk)
    digest = md5.hexdigest()
    md5_path = zip_path.with_suffix(".md5")
    md5_path.write_text(f"{digest}  {zip_path.name}\n", encoding="utf-8")
    return md5_path


def cmd_package(args: argparse.Namespace) -> int:
    """Build the firmware, create a CPack ZIP package, and generate an MD5 sidecar file."""
    extra = _collect_extra_cmake_args(args)
    # If any version arg was explicitly provided, force reconfigure so the new
    # APP_VERSION_* values are written to the CMake cache and picked up by CPack.
    rc = cmake_configure(
        args.vendor,
        args.profile,
        extra,
        force=args.reconfigure or _version_args_provided(args),
    )
    if rc != 0:
        return rc
    rc = cmake_build(args.vendor, args.profile)
    if rc != 0:
        return rc
    bdir = build_dir(args.vendor, args.profile)
    rc = run(["cpack"], cwd=bdir)
    if rc != 0:
        return rc

    # Find the generated ZIP and produce an MD5 sidecar file next to it.
    zip_files = sorted(bdir.glob("*.zip"))
    if not zip_files:
        print("[build.py] WARNING: No ZIP file found in build dir after cpack.")
        return 0

    for zip_path in zip_files:
        md5_path = _generate_md5(zip_path)
        print(f"[build.py] MD5: {md5_path.name}")
        print(f"[build.py]      {md5_path.read_text(encoding='utf-8').strip()}")

    return 0


# =============================================================================
# RTT Log Streaming (SEGGER RTT via OpenOCD)
# =============================================================================

# Board configuration file at the repository root.
RTT_BOARD_CFG: str = "stm32h563_openocd.cfg"

# Symbol name of the SEGGER RTT control block in the target ELF.
RTT_SYMBOL: str = "_SEGGER_RTT"

# Size of the search area handed to OpenOCD's "rtt setup" command.
RTT_SEARCH_SIZE: int = 0x400

# Identifier OpenOCD uses to locate the control block (SEGGER_RTT_ID).
RTT_ID: str = "SEGGER RTT"

# First TCP port tried for the OpenOCD RTT server. If it is busy, the next
# RTT_PORT_ATTEMPTS - 1 ports are tried in sequence.
RTT_DEFAULT_PORT: int = 9090
RTT_PORT_ATTEMPTS: int = 10

# Delay (ms) OpenOCD waits after "reset run" before attaching RTT. The
# application must boot and run SEGGER_RTT_Init() first; attaching earlier
# fails to find the control block.
RTT_BOOT_DELAY_MS: int = 300

# Maximum seconds to wait for the OpenOCD RTT server to accept connections.
RTT_CONNECT_TIMEOUT_S: float = 20.0

# Socket receive timeout so the loop can re-check the duration deadline.
RTT_RECV_POLL_S: float = 0.5
RTT_RECV_CHUNK: int = 4096

# Seconds to wait after SIGTERM before SIGKILL when stopping OpenOCD.
OPENOCD_TERM_GRACE_S: float = 5.0

# Lines of OpenOCD output matching this pattern are surfaced on failure.
_OPENOCD_ERROR_PATTERN = re.compile(
    r"(?i)error|fail|can't|cannot|not found|unable|no device"
)


class RttError(Exception):
    """Raised when an RTT capture cannot be started or completed."""


@dataclass
class _RttStats:
    """Running totals for an RTT capture session."""

    lines: int = 0
    bytes_received: int = 0


def _version_key(path: Path) -> tuple[int, ...]:
    """Return a sort key built from the numeric components of a path."""
    return tuple(int(n) for n in re.findall(r"\d+", str(path)))


def _stm32cubeide_roots() -> list[Path]:
    """Return candidate STM32CubeIDE install roots.

    STM32CubeIDE_PATH (if set) is the only root searched. Otherwise every
    /opt/st/stm32cubeide_* directory is considered.
    """
    env_root = os.environ.get("STM32CubeIDE_PATH")
    if env_root:
        return [Path(env_root)]
    return sorted(Path("/opt/st").glob("stm32cubeide_*"))


def find_openocd(override: str | None) -> Path:
    """Locate the ST-bundled OpenOCD binary (supports STM32H5).

    The system OpenOCD (e.g. /usr/bin/openocd 0.11) lacks target/stm32h5x.cfg,
    so the STM32CubeIDE external-tools copy is required. The highest version
    is used when several installs match.

    Raises:
        RttError: If no usable binary can be found.
    """
    if override:
        path = Path(override)
        if not path.is_file():
            raise RttError(f"OpenOCD binary not found: {path}")
        return path

    exe_name = "openocd.exe" if sys.platform == "win32" else "openocd"
    pattern = (
        f"plugins/com.st.stm32cube.ide.mcu.externaltools.openocd*/tools/bin/{exe_name}"
    )
    matches = [
        p for root in _stm32cubeide_roots() for p in root.glob(pattern) if p.is_file()
    ]
    if not matches:
        raise RttError(
            "ST-bundled OpenOCD not found (searched "
            f"{pattern}). Install STM32CubeIDE, set STM32CubeIDE_PATH, "
            "or pass --openocd-path."
        )
    return max(matches, key=_version_key)


def find_st_scripts(override: str | None) -> Path:
    """Locate the ST OpenOCD scripts directory (interface/ and target/).

    Raises:
        RttError: If no scripts directory can be found.
    """
    if override:
        path = Path(override)
        if not path.is_dir():
            raise RttError(f"OpenOCD scripts directory not found: {path}")
        return path

    pattern = (
        "plugins/com.st.stm32cube.ide.mcu.debug.openocd*/resources/openocd/st_scripts"
    )
    matches = [
        p for root in _stm32cubeide_roots() for p in root.glob(pattern) if p.is_dir()
    ]
    if not matches:
        raise RttError(
            "OpenOCD st_scripts directory not found (searched "
            f"{pattern}). Install STM32CubeIDE, set STM32CubeIDE_PATH, "
            "or pass --openocd-scripts."
        )
    return max(matches, key=_version_key)


def find_arm_tool(name: str) -> str:
    """Locate an arm-none-eabi-<name> tool.

    Checks PATH first, then GNU-tools-for-STM32/bin under STM32CLT_PATH
    (same convention as .vscode/launch.json and tools/flash_nucleo.py).

    Raises:
        RttError: If the tool cannot be found.
    """
    exe = f"arm-none-eabi-{name}"
    if sys.platform == "win32":
        exe += ".exe"
    found = shutil.which(exe)
    if found:
        return found

    clt_path = os.environ.get("STM32CLT_PATH")
    if clt_path:
        candidate = Path(clt_path) / "GNU-tools-for-STM32" / "bin" / exe
        if candidate.is_file():
            return str(candidate)

    raise RttError(
        f"{exe} not found on PATH or under STM32CLT_PATH. Install "
        "STM32CubeCLT and set STM32CLT_PATH."
    )


def resolve_rtt_address(elf: Path) -> int:
    """Return the address of the _SEGGER_RTT control block in an ELF.

    Raises:
        RttError: If the ELF is missing, nm fails, or the symbol is not
            present exactly once.
    """
    if not elf.is_file():
        raise RttError(f"ELF not found: {elf}. Build the project first.")

    nm = find_arm_tool("nm")
    result = subprocess.run([nm, str(elf)], capture_output=True, text=True, check=False)
    if result.returncode != 0:
        raise RttError(f"{nm} failed: {result.stderr.strip()}")

    addresses: list[str] = []
    for line in result.stdout.splitlines():
        parts = line.split()
        if len(parts) == 3 and parts[2] == RTT_SYMBOL:
            addresses.append(parts[0])

    if not addresses:
        raise RttError(
            f"Symbol {RTT_SYMBOL} not found in {elf}. Is RTT enabled in this build?"
        )
    if len(addresses) > 1:
        raise RttError(f"Symbol {RTT_SYMBOL} is ambiguous in {elf}")
    return int(addresses[0], 16)


def find_free_port(start: int, attempts: int) -> int:
    """Return the first loopback TCP port in [start, start + attempts).

    Raises:
        RttError: If every candidate port is in use.
    """
    for port in range(start, start + attempts):
        with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as sock:
            try:
                sock.bind(("127.0.0.1", port))
            except OSError:
                continue
            return port
    raise RttError(
        f"No free TCP port in range {start}-{start + attempts - 1}. "
        "Use --port to pick another."
    )


def build_openocd_command(
    openocd: Path,
    scripts: Path,
    cfg: Path,
    serial: str | None,
    rtt_addr: int,
    port: int,
) -> list[str]:
    """Assemble the OpenOCD command line that serves RTT over TCP."""
    cmd: list[str] = [str(openocd), "-s", str(scripts)]
    if serial:
        cmd.extend(["-c", f"adapter serial {serial}"])
    cmd.extend(
        [
            "-f",
            str(cfg),
            "-c",
            "gdb_port disabled; telnet_port disabled; tcl_port disabled",
            "-c",
            "init",
            "-c",
            "reset run",
            # Give the application time to boot before attaching RTT.
            "-c",
            f"sleep {RTT_BOOT_DELAY_MS}",
            "-c",
            f'rtt setup 0x{rtt_addr:08x} 0x{RTT_SEARCH_SIZE:x} "{RTT_ID}"',
            "-c",
            "rtt start",
            "-c",
            f"rtt server start {port} 0",
        ]
    )
    return cmd


def _pump_openocd_output(proc: subprocess.Popen, lines: list[str]) -> None:
    """Forward OpenOCD output to stderr and keep a copy for diagnostics."""
    if proc.stdout is None:
        return
    for raw in proc.stdout:
        line = raw.rstrip()
        lines.append(line)
        print(f"[openocd] {line}", file=sys.stderr, flush=True)


def _openocd_diagnostics(lines: list[str]) -> str:
    """Return the most relevant OpenOCD output lines for an error message."""
    hits = [ln for ln in lines if _OPENOCD_ERROR_PATTERN.search(ln)]
    tail = hits[-8:] if hits else lines[-8:]
    return "\n".join(tail) or "(no OpenOCD output captured)"


def wait_for_rtt_server(
    port: int, proc: subprocess.Popen, lines: list[str]
) -> socket.socket:
    """Block until the OpenOCD RTT TCP server accepts a connection.

    Raises:
        RttError: If OpenOCD exits or the server does not come up in time.
    """
    deadline = time.monotonic() + RTT_CONNECT_TIMEOUT_S
    while True:
        if proc.poll() is not None:
            raise RttError(
                f"OpenOCD exited with code {proc.returncode} before the RTT "
                "server started. Check that the board is connected and "
                "powered, and that --sn matches the ST-LINK.\n"
                f"{_openocd_diagnostics(lines)}"
            )
        try:
            return socket.create_connection(("127.0.0.1", port), timeout=1.0)
        except OSError:
            if time.monotonic() >= deadline:
                raise RttError(
                    "Timed out waiting for the RTT server on port "
                    f"{port}. The RTT control block may not have been "
                    "found.\n"
                    f"{_openocd_diagnostics(lines)}"
                ) from None
            time.sleep(0.25)


def _emit_text(text: str, out_fh, stats: _RttStats) -> None:
    """Write decoded text to the log file and stdout, updating stats."""
    if not text:
        return
    out_fh.write(text)
    out_fh.flush()
    sys.stdout.write(text)
    sys.stdout.flush()
    stats.lines += text.count("\n")


def stream_rtt(
    sock: socket.socket,
    out_fh,
    duration: float | None,
    stats: _RttStats,
) -> None:
    """Relay RTT bytes from the socket to the log file and stdout.

    Bytes are decoded incrementally as UTF-8 with errors='replace', so
    multi-byte characters split across reads are handled correctly.

    Raises:
        RttError: If the OpenOCD side closes the connection.
    """
    decoder = codecs.getincrementaldecoder("utf-8")(errors="replace")
    deadline = None if duration is None else time.monotonic() + duration
    sock.settimeout(RTT_RECV_POLL_S)

    while deadline is None or time.monotonic() < deadline:
        try:
            data = sock.recv(RTT_RECV_CHUNK)
        except TimeoutError:
            continue
        if not data:
            raise RttError("RTT connection closed by OpenOCD")
        stats.bytes_received += len(data)
        _emit_text(decoder.decode(data), out_fh, stats)

    _emit_text(decoder.decode(b"", final=True), out_fh, stats)


def stop_openocd(proc: subprocess.Popen) -> None:
    """Terminate OpenOCD: SIGTERM, then SIGKILL after a grace period."""
    if proc.poll() is not None:
        return
    proc.terminate()
    try:
        proc.wait(timeout=OPENOCD_TERM_GRACE_S)
    except subprocess.TimeoutExpired:
        print("[build.py] OpenOCD did not exit after SIGTERM, sending SIGKILL")
        proc.kill()
        proc.wait()


def cmd_rtt(args: argparse.Namespace) -> int:
    """Stream SEGGER RTT logs from the target to a file and stdout.

    Launches the ST-bundled OpenOCD with an RTT TCP server, connects to it
    from Python, and relays the stream until Ctrl+C or --duration elapses.
    """
    bdir = build_dir(args.vendor, args.profile)
    elf = Path(args.elf) if args.elf else bdir / "application" / "jerry_app.elf"
    cfg = PROJECT_ROOT / RTT_BOARD_CFG

    try:
        openocd = find_openocd(args.openocd_path)
        scripts = find_st_scripts(args.openocd_scripts)
        if not cfg.is_file():
            raise RttError(f"Board config not found: {cfg}")
        rtt_addr = resolve_rtt_address(elf)
        port = find_free_port(args.port, RTT_PORT_ATTEMPTS)
    except RttError as exc:
        print(f"[build.py] ERROR: {exc}")
        return 1

    if args.output:
        output = Path(args.output)
    else:
        stamp = time.strftime("%Y%m%d_%H%M%S")
        output = bdir / f"rtt_{stamp}.log"
    output.parent.mkdir(parents=True, exist_ok=True)

    cmd = build_openocd_command(
        openocd, scripts, cfg, args.serial_number, rtt_addr, port
    )
    print(f"[build.py] ELF: {elf}")
    print(f"[build.py] {RTT_SYMBOL} @ 0x{rtt_addr:08x}")
    print(f"[build.py] OpenOCD: {openocd}")
    print(f"[build.py] RTT TCP port: {port}")
    print(f"[build.py] Output file: {output}")
    print(f"[build.py] Running: {' '.join(cmd)}\n")

    stats = _RttStats()
    rc = 0
    proc: subprocess.Popen | None = None
    pump: threading.Thread | None = None
    sock: socket.socket | None = None
    openocd_lines: list[str] = []

    with output.open("w", encoding="utf-8", errors="replace") as out_fh:
        try:
            proc = subprocess.Popen(
                cmd,
                cwd=PROJECT_ROOT,
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                text=True,
                encoding="utf-8",
                errors="replace",
                bufsize=1,
            )
            pump = threading.Thread(
                target=_pump_openocd_output,
                args=(proc, openocd_lines),
                daemon=True,
            )
            pump.start()

            sock = wait_for_rtt_server(port, proc, openocd_lines)
            print("[build.py] Connected to RTT server. Press Ctrl+C to stop.\n")
            stream_rtt(sock, out_fh, args.duration, stats)
        except KeyboardInterrupt:
            print("\n[build.py] Interrupted by user, stopping capture.")
        except RttError as exc:
            print(f"[build.py] ERROR: {exc}")
            if proc is not None and proc.poll() is not None:
                print(_openocd_diagnostics(openocd_lines))
            rc = 1
        except OSError as exc:
            print(f"[build.py] ERROR: failed to launch or read OpenOCD: {exc}")
            rc = 1
        finally:
            if sock is not None:
                sock.close()
            if proc is not None:
                print("[build.py] Stopping OpenOCD...")
                stop_openocd(proc)
                print(f"[build.py] OpenOCD exited with code {proc.returncode}")
            if pump is not None:
                pump.join(timeout=2)

    print(
        f"\n[build.py] RTT capture complete: {stats.lines} lines, "
        f"{stats.bytes_received} bytes received"
    )
    print(f"[build.py] Log saved to: {output}")
    return rc


# =============================================================================
# Argument Parsing
# =============================================================================


def _collect_extra_cmake_args(args: argparse.Namespace) -> list[str]:
    """
    Translate parsed optional feature flags into CMake -D arguments,
    overriding the defaults in CMAKE_DEFAULTS.
    """
    extra: list[str] = []

    if args.enable_i2c_scan:
        extra.append("-DCMAKE_ENABLE_I2C_DEVICE_SCAN=ON")
    if args.cppcheck_addons:
        extra.append("-DCPPCHECK_USE_ADDONS=ON")
    if args.disable_modbus_rtu:
        extra.append("-DMODBUS_ENABLE_RTU=OFF")
    if args.disable_modbus_ascii:
        extra.append("-DMODBUS_ENABLE_ASCII=OFF")
    if args.disable_modbus_tcp:
        extra.append("-DMODBUS_ENABLE_TCP=OFF")

    # Application version overrides (passed to CMake cache vars APP_VERSION_*)
    if getattr(args, "version_major", None) is not None:
        extra.append(f"-DAPP_VERSION_MAJOR={args.version_major}")
    if getattr(args, "version_minor", None) is not None:
        extra.append(f"-DAPP_VERSION_MINOR={args.version_minor}")
    if getattr(args, "version_patch", None) is not None:
        extra.append(f"-DAPP_VERSION_PATCH={args.version_patch}")

    # Pass through any raw -D flags from --cmake-arg
    extra.extend(args.cmake_arg or [])

    return extra


def build_parser() -> argparse.ArgumentParser:
    """Build and return the top-level argument parser with all sub-commands."""
    parser = argparse.ArgumentParser(
        prog="build.py",
        description="Jerry Firmware Build Script",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog=__doc__,
    )

    # -------------------------------------------------------------------------
    # Sub-commands
    # -------------------------------------------------------------------------
    subparsers = parser.add_subparsers(dest="command", metavar="COMMAND")

    # configure
    p_configure = subparsers.add_parser("configure", help="Run CMake configure only")
    _add_common_args(p_configure)

    # build (default)
    p_build = subparsers.add_parser(
        "build", help="Configure (if needed) + build jerry_app [default]"
    )
    _add_common_args(p_build)

    # clean
    p_clean = subparsers.add_parser(
        "clean", help="Remove build directory for selected vendor/profile"
    )
    _add_vendor_profile_args(p_clean)

    # clean-all
    subparsers.add_parser("clean-all", help="Remove all build directories")

    # flash
    p_flash = subparsers.add_parser("flash", help="Flash firmware to device")
    _add_vendor_profile_args(p_flash)
    p_flash.add_argument(
        "--sn",
        default=None,
        dest="serial_number",
        metavar="SN",
        help="Target device serial number",
    )

    # rtt
    p_rtt = subparsers.add_parser(
        "rtt",
        help="Stream SEGGER RTT logs from the target to a file (+ stdout)",
        description=(
            "Stream live SEGGER RTT logs from the connected board. Launches "
            "the ST-bundled OpenOCD with an RTT TCP server, then relays the "
            "stream to --output and stdout. Stops on Ctrl+C or after "
            "--duration seconds."
        ),
    )
    _add_vendor_profile_args(p_rtt)
    p_rtt.add_argument(
        "--sn",
        default=None,
        dest="serial_number",
        metavar="SN",
        help="ST-LINK serial number (needed only when several boards are connected)",
    )
    p_rtt.add_argument(
        "--output",
        default=None,
        metavar="PATH",
        help="Log file to write (default: build/<vendor>-<Profile>/"
        "rtt_<timestamp>.log)",
    )
    p_rtt.add_argument(
        "--duration",
        type=float,
        default=None,
        metavar="SECONDS",
        help="Stop after SECONDS (default: run until Ctrl+C)",
    )
    p_rtt.add_argument(
        "--elf",
        default=None,
        metavar="PATH",
        help="ELF to read the _SEGGER_RTT address from (default: the "
        "selected profile's jerry_app.elf)",
    )
    p_rtt.add_argument(
        "--port",
        type=int,
        default=RTT_DEFAULT_PORT,
        metavar="PORT",
        help=f"First loopback TCP port for the OpenOCD RTT server "
        f"(default: {RTT_DEFAULT_PORT}, falls back to next free port)",
    )
    p_rtt.add_argument(
        "--openocd-path",
        default=None,
        metavar="PATH",
        help="OpenOCD binary (default: auto-detect STM32CubeIDE's copy; "
        "honors STM32CubeIDE_PATH)",
    )
    p_rtt.add_argument(
        "--openocd-scripts",
        default=None,
        metavar="DIR",
        help="OpenOCD st_scripts directory (default: auto-detect from STM32CubeIDE)",
    )

    # lint
    p_lint = subparsers.add_parser("lint", help="Run all static analysis tools")
    _add_common_args(p_lint)

    # format
    p_format = subparsers.add_parser(
        "format", help="Run clang-format on C/C++ and Python sources"
    )
    _add_common_args(p_format)

    # package
    p_package = subparsers.add_parser(
        "package", help="Build + create CPack ZIP package"
    )
    _add_common_args(p_package)

    return parser


def _add_vendor_profile_args(parser: argparse.ArgumentParser) -> None:
    """Add --vendor and --profile arguments to a subparser."""
    parser.add_argument(
        "--vendor",
        default="stm",
        choices=SUPPORTED_VENDORS,
        help="Microcontroller vendor (default: stm)",
    )
    parser.add_argument(
        "--profile",
        default="debug",
        choices=list(PROFILE_MAP.keys()),
        help="Build profile (default: debug)",
    )


def _add_common_args(parser: argparse.ArgumentParser) -> None:
    """Add all common arguments (vendor, profile, feature flags) to a subparser."""
    _add_vendor_profile_args(parser)

    parser.add_argument(
        "--reconfigure",
        action="store_true",
        help="Force re-run of CMake configure even if CMakeCache.txt exists",
    )

    # Optional feature flags (override CMAKE_DEFAULTS)
    feat = parser.add_argument_group("Optional Features")
    feat.add_argument(
        "--enable-i2c-scan",
        action="store_true",
        dest="enable_i2c_scan",
        help="Enable I2C bus scanning at startup (CMAKE_CMAKE_ENABLE_I2C_DEVICE_SCAN=ON)",
    )
    feat.add_argument(
        "--cppcheck-addons",
        action="store_true",
        dest="cppcheck_addons",
        help="Enable cppcheck MISRA and naming addons (CPPCHECK_USE_ADDONS=ON)",
    )
    feat.add_argument(
        "--disable-modbus-rtu",
        action="store_true",
        dest="disable_modbus_rtu",
        help="Disable Modbus RTU protocol (MODBUS_ENABLE_RTU=OFF)",
    )
    feat.add_argument(
        "--disable-modbus-ascii",
        action="store_true",
        dest="disable_modbus_ascii",
        help="Disable Modbus ASCII protocol (MODBUS_ENABLE_ASCII=OFF)",
    )
    feat.add_argument(
        "--disable-modbus-tcp",
        action="store_true",
        dest="disable_modbus_tcp",
        help="Disable Modbus TCP protocol (MODBUS_ENABLE_TCP=OFF)",
    )

    # Application version (override CMake cache vars APP_VERSION_*)
    ver = parser.add_argument_group("Application Version")
    ver.add_argument(
        "--version-major",
        default=None,
        dest="version_major",
        metavar="N",
        help="Override application version major (APP_VERSION_MAJOR, default: 1)",
    )
    ver.add_argument(
        "--version-minor",
        default=None,
        dest="version_minor",
        metavar="N",
        help="Override application version minor (APP_VERSION_MINOR, default: 0)",
    )
    ver.add_argument(
        "--version-patch",
        default=None,
        dest="version_patch",
        metavar="N",
        help="Override application version patch (APP_VERSION_PATCH, default: 0)",
    )

    # Escape hatch for arbitrary CMake -D flags
    parser.add_argument(
        "--cmake-arg",
        action="append",
        metavar="-DKEY=VALUE",
        help="Pass additional CMake -D argument (can be repeated)",
    )


# =============================================================================
# Entry Point
# =============================================================================

COMMAND_MAP = {
    "configure": cmd_configure,
    "build": cmd_build,
    "clean": cmd_clean,
    "clean-all": cmd_clean_all,
    "flash": cmd_flash,
    "rtt": cmd_rtt,
    "lint": cmd_lint,
    "format": cmd_format,
    "package": cmd_package,
}


def main() -> int:
    """Parse arguments and dispatch to the appropriate command handler."""
    parser = build_parser()
    args = parser.parse_args()

    # Default command is 'build' when none is specified
    if args.command is None:
        args.command = "build"
        # Apply defaults for vendor/profile/flags that build needs
        if not hasattr(args, "vendor"):
            args.vendor = "stm"
        if not hasattr(args, "profile"):
            args.profile = "debug"
        if not hasattr(args, "reconfigure"):
            args.reconfigure = False
        if not hasattr(args, "enable_i2c_scan"):
            args.enable_i2c_scan = False
        if not hasattr(args, "cppcheck_addons"):
            args.cppcheck_addons = False
        if not hasattr(args, "disable_modbus_rtu"):
            args.disable_modbus_rtu = False
        if not hasattr(args, "disable_modbus_ascii"):
            args.disable_modbus_ascii = False
        if not hasattr(args, "disable_modbus_tcp"):
            args.disable_modbus_tcp = False
        if not hasattr(args, "cmake_arg"):
            args.cmake_arg = []

    handler = COMMAND_MAP.get(args.command)
    if handler is None:
        parser.print_help()
        return 1

    cmake_profile = PROFILE_MAP.get(getattr(args, "profile", "debug"), "Debug")
    vendor = getattr(args, "vendor", "stm")
    print(f"[build.py] Vendor: {vendor}  |  Profile: {cmake_profile}")
    print(f"[build.py] Build dir: build/{vendor}-{cmake_profile}")

    return handler(args)


if __name__ == "__main__":
    sys.exit(main())
