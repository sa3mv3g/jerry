"""Register Map Parser for Jerry Device Integration Tests.

Parses config/jerry_registers.json and exposes register lookup helpers and
32-bit packing/unpacking utilities matching the firmware wire format so test
code never hardcodes register addresses.
"""

import json
import pathlib
import struct
from typing import Any

_REGISTER_MAP_PATH = (
    pathlib.Path(__file__).resolve().parent.parent.parent
    / "config"
    / "jerry_registers.json"
)


_REGS_PER_32BIT = 2


def pack_float32_to_registers(value: float) -> list[int]:
    """Pack a float32 into two 16-bit Modbus registers (little-endian words)."""
    raw = struct.pack("<f", value)
    return [
        int.from_bytes(raw[0:2], byteorder="little"),
        int.from_bytes(raw[2:4], byteorder="little"),
    ]


def unpack_registers_to_float32(registers: list[int]) -> float:
    """Unpack two 16-bit Modbus registers into a float32."""
    if len(registers) != _REGS_PER_32BIT:
        raise ValueError("Expected exactly two registers for float32")
    raw = registers[0].to_bytes(2, "little") + registers[1].to_bytes(
        2, "little"
    )
    return float(struct.unpack("<f", raw)[0])


def pack_uint32_to_registers(value: int) -> list[int]:
    """Pack a uint32 into two 16-bit Modbus registers (high word first)."""
    return [(value >> 16) & 0xFFFF, value & 0xFFFF]


def unpack_registers_to_uint32(registers: list[int]) -> int:
    """Unpack two 16-bit Modbus registers (high word first) into a uint32."""
    if len(registers) != _REGS_PER_32BIT:
        raise ValueError("Expected exactly two registers for uint32")
    return ((registers[0] & 0xFFFF) << 16) | (registers[1] & 0xFFFF)


class RegisterMap:
    """Parses jerry_registers.json and provides register address lookups."""

    def __init__(self, json_path: pathlib.Path = _REGISTER_MAP_PATH) -> None:
        """Load and parse the register map JSON file."""
        with open(json_path, encoding="utf-8") as f:
            data: dict[str, Any] = json.load(f)

        registers = data["registers"]
        self._coils: dict[str, dict[str, Any]] = {
            r["name"]: r for r in registers.get("coils", [])
        }
        self._discrete_inputs: dict[str, dict[str, Any]] = {
            r["name"]: r for r in registers.get("discrete_inputs", [])
        }
        self._holding_registers: dict[str, dict[str, Any]] = {
            r["name"]: r for r in registers.get("holding_registers", [])
        }
        self._input_registers: dict[str, dict[str, Any]] = {
            r["name"]: r for r in registers.get("input_registers", [])
        }

    # ------------------------------------------------------------------
    # Collection helpers
    # ------------------------------------------------------------------

    def all_coils(self) -> list[dict[str, Any]]:
        """Return all coil entries sorted by address."""
        return sorted(self._coils.values(), key=lambda r: r["address"])

    def all_discrete_inputs(self) -> list[dict[str, Any]]:
        """Return all discrete input entries sorted by address."""
        return sorted(
            self._discrete_inputs.values(), key=lambda r: r["address"]
        )

    def all_holding_registers(self) -> list[dict[str, Any]]:
        """Return all holding register entries sorted by address."""
        return sorted(
            self._holding_registers.values(), key=lambda r: r["address"]
        )

    def all_input_registers(self) -> list[dict[str, Any]]:
        """Return all input register entries sorted by address."""
        return sorted(
            self._input_registers.values(), key=lambda r: r["address"]
        )

    # ------------------------------------------------------------------
    # Address range helpers
    # ------------------------------------------------------------------

    def coil_min_addr(self) -> int:
        """Return minimum defined coil address."""
        return min(r["address"] for r in self._coils.values())

    def coil_max_addr(self) -> int:
        """Return maximum defined coil address."""
        return max(r["address"] for r in self._coils.values())

    def di_min_addr(self) -> int:
        """Return minimum defined discrete input address."""
        return min(r["address"] for r in self._discrete_inputs.values())

    def di_max_addr(self) -> int:
        """Return maximum defined discrete input address."""
        return max(r["address"] for r in self._discrete_inputs.values())

    def hr_min_addr(self) -> int:
        """Return minimum defined holding register address."""
        return min(r["address"] for r in self._holding_registers.values())

    def hr_max_addr(self) -> int:
        """Return maximum defined holding register address (inclusive)."""
        return max(
            r["address"] + r.get("size", 1) - 1
            for r in self._holding_registers.values()
        )

    def ir_min_addr(self) -> int:
        """Return minimum defined input register address."""
        return min(r["address"] for r in self._input_registers.values())

    def ir_max_addr(self) -> int:
        """Return maximum defined input register address (inclusive)."""
        return max(
            r["address"] + r.get("size", 1) - 1
            for r in self._input_registers.values()
        )

    # ------------------------------------------------------------------
    # Per-item lookups
    # ------------------------------------------------------------------

    def coil(self, name: str) -> int:
        """Return the Modbus address of a coil by name."""
        return self._lookup(self._coils, name, "coil")

    def coil_entry(self, name: str) -> dict[str, Any]:
        """Return the full JSON entry for a coil by name."""
        return self._entry(self._coils, name, "coil")

    def di(self, name: str) -> int:
        """Return the Modbus address of a discrete input by name."""
        return self._lookup(self._discrete_inputs, name, "discrete_input")

    def di_entry(self, name: str) -> dict[str, Any]:
        """Return the full JSON entry for a discrete input by name."""
        return self._entry(self._discrete_inputs, name, "discrete_input")

    def hr(self, name: str) -> int:
        """Return the Modbus address of a holding register by name."""
        return self._lookup(self._holding_registers, name, "holding_register")

    def hr_size(self, name: str) -> int:
        """Return the register count occupied by a holding register."""
        return self._entry(
            self._holding_registers, name, "holding_register"
        ).get("size", 1)

    def hr_access(self, name: str) -> str:
        """Return the access mode of a holding register."""
        return self._entry(
            self._holding_registers, name, "holding_register"
        ).get("access", "read_write")

    def hr_group(self, group: str) -> list[dict[str, Any]]:
        """Return all holding register entries belonging to a group."""
        return [
            r
            for r in self._holding_registers.values()
            if r.get("group") == group
        ]

    def hr_entry(self, name: str) -> dict[str, Any]:
        """Return the full JSON entry for a holding register by name."""
        return self._entry(self._holding_registers, name, "holding_register")

    def ir(self, name: str) -> int:
        """Return the Modbus address of an input register by name."""
        return self._lookup(self._input_registers, name, "input_register")

    def ir_size(self, name: str) -> int:
        """Return the register count occupied by an input register."""
        return self._entry(self._input_registers, name, "input_register").get(
            "size", 1
        )

    def ir_group(self, group: str) -> list[dict[str, Any]]:
        """Return all input register entries belonging to a group."""
        return [
            r for r in self._input_registers.values() if r.get("group") == group
        ]

    def ir_entry(self, name: str) -> dict[str, Any]:
        """Return the full JSON entry for an input register by name."""
        return self._entry(self._input_registers, name, "input_register")

    @staticmethod
    def _lookup(table: dict[str, dict[str, Any]], name: str, kind: str) -> int:
        """Look up a register address by name, raising KeyError if missing."""
        if name not in table:
            available = sorted(table.keys())
            raise KeyError(
                f"No {kind} named '{name}' in register map. "
                f"Available: {available}"
            )
        return int(table[name]["address"])

    @staticmethod
    def _entry(
        table: dict[str, dict[str, Any]], name: str, kind: str
    ) -> dict[str, Any]:
        """Return full register entry by name, raising KeyError if missing."""
        if name not in table:
            available = sorted(table.keys())
            raise KeyError(
                f"No {kind} named '{name}' in register map. "
                f"Available: {available}"
            )
        return table[name]
