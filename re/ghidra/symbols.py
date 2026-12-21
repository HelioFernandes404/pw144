"""Reads re/symbols.toml into the names to apply to the Ghidra project (pure Python, no Ghidra).

Only addresses are applied: functions, globals and struct vtables. Struct field offsets and
constants stay in symbols.toml (they are not program addresses).
"""
import tomllib
from dataclasses import dataclass
from pathlib import Path

HYPOTHESIS_PREFIX = "hyp_"


@dataclass(frozen=True)
class Symbol:
    kind: str  # "function" | "global" | "vtable"
    name: str  # name to give in Ghidra (hypotheses carry HYPOTHESIS_PREFIX)
    address: int
    status: str
    comment: str  # plate comment: signature/type, status, note


def _comment(entry: dict, status: str) -> str:
    lines = [f"symbols.toml: {status}"]
    for key in ("signature", "type", "found_by", "note"):
        if entry.get(key):
            lines.append(f"{key}: {entry[key]}")
    return "\n".join(lines)


def _make(kind: str, key: str, entry: dict, address: int, status: str) -> Symbol | None:
    if status == "deprecated":
        return None
    name = key if status == "confirmed" else HYPOTHESIS_PREFIX + key
    return Symbol(kind, name, address, status, _comment(entry, status))


def load(text: str) -> list[Symbol]:
    data = tomllib.loads(text)
    out: list[Symbol] = []
    for kind, table in (("function", "functions"), ("global", "globals")):
        for key, entry in data.get(table, {}).items():
            if "address" in entry:
                sym = _make(kind, key, entry, entry["address"], entry.get("status", "hypothesis"))
                if sym:
                    out.append(sym)
    for key, entry in data.get("structs", {}).items():
        if "vtable" in entry:
            sym = _make("vtable", f"vtable_{key}", entry, entry["vtable"], entry.get("status", "hypothesis"))
            if sym:
                out.append(sym)
    return sorted(out, key=lambda s: s.address)


def load_file(path: Path) -> list[Symbol]:
    return load(path.read_text(encoding="utf-8"))
