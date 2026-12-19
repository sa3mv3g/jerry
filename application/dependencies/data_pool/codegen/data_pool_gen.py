#!/usr/bin/env python3
"""Data Pool Code Generator.

Generates C headers and source files from a Data Pool JSON manifest using
Jinja2 templates.
"""

from __future__ import annotations

import argparse
import json
import math
import struct
from pathlib import Path
from typing import Any

import jsonschema
from jinja2 import Environment, FileSystemLoader, select_autoescape

MAX_ITEM_SIZE = 64

TYPE_SPECS: dict[str, dict[str, Any]] = {
    "bool": {
        "c_type": "bool",
        "enum": "DATA_POOL_TYPE_BOOL",
        "size": 1,
        "pack": "<?",
        "kind": "bool",
    },
    "uint8": {
        "c_type": "uint8_t",
        "enum": "DATA_POOL_TYPE_UINT8",
        "size": 1,
        "pack": "<B",
        "kind": "uint",
        "min": 0,
        "max": 255,
    },
    "int8": {
        "c_type": "int8_t",
        "enum": "DATA_POOL_TYPE_INT8",
        "size": 1,
        "pack": "<b",
        "kind": "int",
        "min": -128,
        "max": 127,
    },
    "uint16": {
        "c_type": "uint16_t",
        "enum": "DATA_POOL_TYPE_UINT16",
        "size": 2,
        "pack": "<H",
        "kind": "uint",
        "min": 0,
        "max": 65535,
    },
    "int16": {
        "c_type": "int16_t",
        "enum": "DATA_POOL_TYPE_INT16",
        "size": 2,
        "pack": "<h",
        "kind": "int",
        "min": -32768,
        "max": 32767,
    },
    "uint32": {
        "c_type": "uint32_t",
        "enum": "DATA_POOL_TYPE_UINT32",
        "size": 4,
        "pack": "<I",
        "kind": "uint",
        "min": 0,
        "max": 4294967295,
    },
    "int32": {
        "c_type": "int32_t",
        "enum": "DATA_POOL_TYPE_INT32",
        "size": 4,
        "pack": "<i",
        "kind": "int",
        "min": -2147483648,
        "max": 2147483647,
    },
    "float32": {
        "c_type": "float",
        "enum": "DATA_POOL_TYPE_FLOAT32",
        "size": 4,
        "pack": "<f",
        "kind": "float",
    },
    "bytes": {
        "c_type": "uint8_t",
        "enum": "DATA_POOL_TYPE_BYTES",
        "size": None,
        "pack": None,
        "kind": "bytes",
    },
}


def _pack_default(item: dict[str, Any], spec: dict[str, Any]) -> bytes:
    """Pack the item's default value into little-endian raw bytes."""
    name = item["name"]
    kind = spec["kind"]
    default_val = item["default"]

    if kind == "bool":
        if not isinstance(default_val, bool):
            raise ValueError(f"Item '{name}': bool default must be boolean.")
        return struct.pack(spec["pack"], default_val)

    if kind in ("uint", "int"):
        if isinstance(default_val, bool) or not isinstance(default_val, int):
            raise ValueError(f"Item '{name}': integer default required.")
        if default_val < spec["min"] or default_val > spec["max"]:
            raise ValueError(
                f"Item '{name}': default {default_val} out of range."
            )
        return struct.pack(spec["pack"], default_val)

    if kind == "float":
        if isinstance(default_val, bool) or not isinstance(
            default_val, (int, float)
        ):
            raise ValueError(f"Item '{name}': numeric default required.")
        fval = float(default_val)
        if not math.isfinite(fval):
            raise ValueError(f"Item '{name}': default must be finite.")
        return struct.pack(spec["pack"], fval)

    # bytes
    size = item.get("size")
    if not isinstance(size, int) or size < 1 or size > MAX_ITEM_SIZE:
        raise ValueError(f"Item '{name}': bytes type requires valid size.")
    if not isinstance(default_val, list) or len(default_val) != size:
        raise ValueError(
            f"Item '{name}': bytes default must be a list of {size} ints."
        )
    return bytes(default_val)


def _format_int_bounds(
    name: str, lo: Any, hi: Any, spec: dict[str, Any]
) -> tuple[str, str]:
    """Validate integer bounds and return C literal pair."""
    if not isinstance(lo, int) or not isinstance(hi, int):
        raise ValueError(f"Item '{name}': integer bounds required.")
    if lo < spec["min"] or hi > spec["max"]:
        raise ValueError(f"Item '{name}': bounds exceed type range.")
    suffix = "ULL" if spec["kind"] == "uint" else "LL"
    return f"{lo}{suffix}", f"{hi}{suffix}"


def _format_bounds(
    item: dict[str, Any], spec: dict[str, Any]
) -> dict[str, Any]:
    """Validate and format C literals for item bounds."""
    name = item["name"]
    kind = spec["kind"]
    has_min = "min" in item
    has_max = "max" in item

    if has_min != has_max:
        raise ValueError(f"Item '{name}': both 'min' and 'max' must be set.")

    result: dict[str, Any] = {
        "has_bounds": False,
        "min_i64_c": "0LL",
        "max_i64_c": "0LL",
        "min_u64_c": "0ULL",
        "max_u64_c": "0ULL",
        "min_f32_c": "0.0F",
        "max_f32_c": "0.0F",
    }

    if not has_min:
        return result

    if kind in ("bool", "bytes"):
        raise ValueError(f"Item '{name}': bounds not supported for {kind}.")

    lo = item["min"]
    hi = item["max"]
    default_val = item["default"]

    if lo > hi:
        raise ValueError(f"Item '{name}': min ({lo}) > max ({hi}).")
    if default_val < lo or default_val > hi:
        raise ValueError(
            f"Item '{name}': default ({default_val}) outside [{lo}, {hi}]."
        )

    result["has_bounds"] = True
    if kind == "int":
        lo_c, hi_c = _format_int_bounds(name, lo, hi, spec)
        result["min_i64_c"] = lo_c
        result["max_i64_c"] = hi_c
    elif kind == "uint":
        lo_c, hi_c = _format_int_bounds(name, lo, hi, spec)
        result["min_u64_c"] = lo_c
        result["max_u64_c"] = hi_c
    else:
        lo_f = float(lo)
        hi_f = float(hi)
        if not (math.isfinite(lo_f) and math.isfinite(hi_f)):
            raise ValueError(f"Item '{name}': float bounds must be finite.")
        result["min_f32_c"] = f"{lo_f!r}F"
        result["max_f32_c"] = f"{hi_f!r}F"

    return result


def _prepare_items(raw_items: list[dict[str, Any]]) -> list[dict[str, Any]]:
    """Validate manifest entries and enrich them for template rendering."""
    seen_names: set[str] = set()
    seen_nvm_keys: set[int] = set()
    prepared: list[dict[str, Any]] = []

    for item in raw_items:
        name = item["name"]
        upper_name = name.upper()
        lower_name = name.lower()

        if upper_name in seen_names:
            raise ValueError(f"Duplicate item name: '{name}'.")
        seen_names.add(upper_name)

        persistent = bool(item["persistent"])
        if persistent:
            if "nvm_key" not in item:
                raise ValueError(
                    f"Persistent item '{name}' must define 'nvm_key'."
                )
            nvm_key = int(item["nvm_key"])
            if nvm_key in seen_nvm_keys:
                raise ValueError(
                    f"Duplicate nvm_key {nvm_key} on item '{name}'."
                )
            seen_nvm_keys.add(nvm_key)
        else:
            nvm_key = int(item.get("nvm_key", 0))

        spec = TYPE_SPECS[item["type"]]
        raw_bytes = _pack_default(item, spec)
        size_bytes = len(raw_bytes)
        if size_bytes > MAX_ITEM_SIZE:
            raise ValueError(
                f"Item '{name}': size {size_bytes} exceeds {MAX_ITEM_SIZE}."
            )

        bounds = _format_bounds(item, spec)
        bytes_c = ", ".join(f"0x{b:02X}U" for b in raw_bytes)

        entry = {
            "name": name,
            "upper_name": upper_name,
            "lower_name": lower_name,
            "type": item["type"],
            "c_type": spec["c_type"],
            "data_type_enum": spec["enum"],
            "size_bytes": size_bytes,
            "protection": item["protection"],
            "persistent": persistent,
            "nvm_key": nvm_key,
            "default_bytes_c": bytes_c,
        }
        entry.update(bounds)
        prepared.append(entry)

    return prepared


def generate_data_pool(
    config_path: Path,
    output_dir: Path,
    template_dir: Path | None = None,
    schema_path: Path | None = None,
) -> None:
    """Validate manifest and generate Data Pool C/H files."""
    base_dir = Path(__file__).parent
    if template_dir is None:
        template_dir = base_dir / "templates"
    if schema_path is None:
        schema_path = base_dir / "schema" / "data_pool_manifest.schema.json"

    with open(config_path, encoding="utf-8") as cfg_file:
        data = json.load(cfg_file)

    with open(schema_path, encoding="utf-8") as sch_file:
        schema = json.load(sch_file)

    jsonschema.validate(instance=data, schema=schema)
    items = _prepare_items(data["items"])

    output_dir.mkdir(parents=True, exist_ok=True)
    env = Environment(
        loader=FileSystemLoader(str(template_dir)),
        autoescape=select_autoescape(default=False),
        trim_blocks=True,
        lstrip_blocks=True,
        keep_trailing_newline=True,
    )

    targets = (
        ("data_pool_items.h.j2", "data_pool_items.h"),
        ("data_pool_helpers.h.j2", "data_pool_helpers.h"),
        ("data_pool_items.c.j2", "data_pool_items.c"),
    )

    for tmpl_name, out_name in targets:
        rendered = env.get_template(tmpl_name).render(items=items)
        out_path = output_dir / out_name
        with open(out_path, "w", encoding="utf-8") as out_file:
            out_file.write(rendered)

    print(f"Generated Data Pool files in {output_dir}")


def main() -> None:
    """CLI entry point for Data Pool code generation."""
    parser = argparse.ArgumentParser(description="Data Pool Code Generator")
    parser.add_argument(
        "--config", required=True, help="Path to JSON manifest."
    )
    parser.add_argument(
        "--output-dir", required=True, help="Output directory."
    )
    parser.add_argument(
        "--template-dir",
        required=False,
        help="Optional template directory.",
    )
    args = parser.parse_args()

    template_dir = Path(args.template_dir) if args.template_dir else None
    generate_data_pool(Path(args.config), Path(args.output_dir), template_dir)


if __name__ == "__main__":
    main()
