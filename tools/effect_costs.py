#!/usr/bin/env python3
"""What each effect costs: flash on a device, render time on the host, fps on a panel.

Writes docs/effect-costs.json and docs/EFFECT-COSTS.md. Four sources, one
subcommand each, and a fifth that merges them:

  flash   reads an ESP-IDF build of tools/effect_costs/matrix-s3.yaml: the
          linker map for what was kept and how big it is after relaxation, and
          the component's object files for who references what. Each effect is
          its own function in its own section (-ffunction-sections), so the
          bytes an effect owns are its function, its literal pool, and every
          helper, constant table and string that no other effect and no part of
          the engine can reach. See "How flash is attributed" below.
  bench   runs tools/sim's wled_fx_bench at 64x64, 128x64, 128x128 and 256x64
          (or the --sizes given) and keeps the microseconds per frame. Host
          numbers, so only their order means much. A run of some sizes only
          replaces those columns and keeps the others.
  tour    drives a device's web API: picks each effect in turn on an effect
          select, waits, and reads an fps sensor (and render and output time
          sensors if it has them).
  totals  checks the attribution against a delta measured by two compiles:
          what a set of effects owns plus the shared helpers only that set
          uses has to land within --tolerance percent of it.
  write   merges whatever it is given into the JSON and the Markdown table,
          keeping the parts it was not given from the JSON already there.
  check   fails if the flash part of the committed JSON no longer matches a
          fresh build, which is what CI runs for main and release tags. With
          --report-only, which CI uses everywhere else, it prints the same
          list and passes. An effect's numbers may move by
          --bytes or --percent, whichever is larger, before it fails: layout
          drift from unrelated code, and between a Windows and a Linux build,
          stays under that, and a real change to an effect goes over it. The
          engine and other rows are reported, not checked.

How flash is attributed
-----------------------

Every allocated section of every wled_fx object file is a node, and every
relocation from one section to a symbol is an edge. The engine's roots are the
kept sections of the front-end objects (wled_fx.cpp, wled_fx_light.cpp and the
entity platforms); everything they reach is engine and belongs to no effect.
Each effect's root is the function its EffectInfo entry names. A node reached
from exactly one effect's root, and not by the engine, is that effect's own; a
node reached from two or more effects is shared and split evenly between them
in the `shared` column. Merged string and constant sections are split into
their individual strings and constants first, so one effect's log text does not
make the whole string pool look shared.

Sizes are the linker map's, after relaxation, including the alignment fill the
linker put after each section. The metadata string and the eight byte
EffectInfo entry count as the effect's `meta`.

`flash` is own + meta: what leaving the effect out of an `effects:` allow-list
gives back, as long as the effects that share its helpers stay in.
`with_shared` adds its share of the shared helpers, so the column sums to
everything the effects cost together.

Usage, from the repository root:

  python tools/effect_costs.py flash --build <ESPHome build dir> --out flash.json
  python tools/effect_costs.py bench --binary tools/sim/build/wled_fx_bench --out bench.json
  python tools/effect_costs.py tour --host panel.local --out panel-128x64.json
  python tools/effect_costs.py totals --flash flash.json --set 1d-only --delta 60924
  python tools/effect_costs.py write --flash flash.json --bench bench.json
  python tools/effect_costs.py check --flash flash.json
"""

from __future__ import annotations

import argparse
import collections
import datetime
import importlib.util
import json
import os
import pathlib
import platform
import re
import subprocess
import sys
import time
import urllib.parse
import urllib.request

ROOT = pathlib.Path(__file__).resolve().parent.parent
COMPONENT = ROOT / "components" / "wled_fx"
JSON_PATH = ROOT / "docs" / "effect-costs.json"
MD_PATH = ROOT / "docs" / "EFFECT-COSTS.md"

SHF_ALLOC = 0x2
SHF_MERGE = 0x10
SHF_STRINGS = 0x20
R_XTENSA_32 = 1

FLAG_1D = 1 << 1
FLAG_2D = 1 << 2
FLAG_VOLUME = 1 << 3
FLAG_FFT = 1 << 4


def load_effect_index():
    """components/wled_fx/effect_index.py, without importing ESPHome."""
    spec = importlib.util.spec_from_file_location("effect_index", COMPONENT / "effect_index.py")
    module = importlib.util.module_from_spec(spec)
    # Registered before it runs: a dataclass looks its own module up there.
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


def kind_of(flags: int) -> str:
    dims = []
    if flags & 1:
        dims.append("0D")
    if flags & FLAG_1D:
        dims.append("1D")
    if flags & FLAG_2D:
        dims.append("2D")
    kind = "+".join(dims[-2:]) if len(dims) > 1 else (dims[0] if dims else "1D")
    if flags & (FLAG_VOLUME | FLAG_FFT):
        kind += " audio"
    return kind


# --- linker map -------------------------------------------------------------

_MAP_FULL = re.compile(r"^ (\S+)\s+(0x[0-9a-fA-F]+)\s+(0x[0-9a-fA-F]+)\s+(\S.*?)\s*$")
_MAP_NAME = re.compile(r"^ ([^\s*]\S*)\s*$")
_MAP_REST = re.compile(r"^\s+(0x[0-9a-fA-F]+)\s+(0x[0-9a-fA-F]+)\s+(\S.*?)\s*$")
_MAP_FILL = re.compile(r"^ \*fill\*\s+(0x[0-9a-fA-F]+)\s+(0x[0-9a-fA-F]+)")


def object_name(path: str) -> str:
    """libsrc.a(wf_effects_2d_a.cpp.obj) and .../wf_effects_2d_a.cpp.o alike."""
    inner = re.search(r"\(([^()]+)\)\s*$", path)
    name = inner.group(1) if inner else path
    return re.split(r"[\\/]", name)[-1]


def parse_map(path: pathlib.Path, wanted: set[str]) -> dict[tuple[str, str], int]:
    """(object, section) to the bytes it takes in the image, fill included."""
    sizes: dict[tuple[str, str], int] = collections.defaultdict(int)
    in_layout = False
    pending = None
    last = None
    with open(path, encoding="utf-8", errors="replace") as handle:
        for raw in handle:
            line = raw.rstrip("\n")
            if not in_layout:
                in_layout = line.startswith("Linker script and memory map")
                continue
            if pending is not None:
                match = _MAP_REST.match(line)
                section, pending = pending, None
                if match:
                    last = _record(sizes, wanted, section, *match.groups())
                    continue
            match = _MAP_FILL.match(line)
            if match:
                if last is not None:
                    sizes[last] += int(match.group(2), 16)
                continue
            match = _MAP_FULL.match(line)
            if match:
                last = _record(sizes, wanted, *match.groups())
                continue
            match = _MAP_NAME.match(line)
            if match:
                pending = match.group(1)
                continue
            if line and not line[0].isspace():
                last = None  # an output section starts; fill after it is not ours
    return dict(sizes)


def _record(sizes, wanted, section, address, size, where):
    obj = object_name(where)
    if obj not in wanted or int(address, 16) == 0:
        return None
    key = (obj, section)
    sizes[key] += int(size, 16)
    return key


# --- object files -----------------------------------------------------------


class ObjectFile:
    """The allocated sections of one object file and the relocations between them."""

    def __init__(self, path: pathlib.Path):
        from elftools.elf.elffile import ELFFile
        from elftools.elf.relocation import RelocationSection

        self.name = path.name
        with open(path, "rb") as handle:
            elf = ELFFile(handle)
            self.sections = []
            for section in elf.iter_sections():
                self.sections.append(
                    {
                        "name": section.name,
                        "flags": section["sh_flags"],
                        "size": section["sh_size"],
                        "entsize": section["sh_entsize"],
                        "data": section.data()
                        if section["sh_flags"] & SHF_MERGE and section["sh_type"] != "SHT_NOBITS"
                        else None,
                    }
                )
            symtab = elf.get_section_by_name(".symtab")
            self.symbols = []
            for symbol in symtab.iter_symbols():
                self.symbols.append(
                    {
                        "name": symbol.name,
                        "bind": symbol["st_info"]["bind"],
                        "type": symbol["st_info"]["type"],
                        "shndx": symbol["st_shndx"],
                        "value": symbol["st_value"],
                    }
                )
            # section index -> [(offset in the section, symbol index, addend)]
            self.relocations = collections.defaultdict(list)
            xtensa = elf["e_machine"] == "EM_XTENSA"
            for section in elf.iter_sections():
                if not isinstance(section, RelocationSection):
                    continue
                target = section["sh_info"]
                if not self.sections[target]["flags"] & SHF_ALLOC:
                    continue
                data = elf.get_section(target).data()
                for reloc in section.iter_relocations():
                    addend = reloc["r_addend"] if reloc.is_RELA() else 0
                    # Xtensa's R_XTENSA_32 keeps its addend in the word being
                    # relocated, not in r_addend, which is always zero. Without
                    # this every pointer into a string pool reads as offset 0.
                    if xtensa and reloc["r_info_type"] == R_XTENSA_32:
                        offset = reloc["r_offset"]
                        addend += int.from_bytes(data[offset : offset + 4], "little")
                    self.relocations[target].append((reloc["r_offset"], reloc["r_info_sym"], addend))
        self.global_sections = {
            s["shndx"]
            for s in self.symbols
            if s["bind"] in ("STB_GLOBAL", "STB_WEAK") and isinstance(s["shndx"], int)
        }

    def is_merge(self, index: int) -> bool:
        return bool(self.sections[index]["flags"] & SHF_MERGE)

    def atom_size(self, index: int, offset: int) -> int:
        section = self.sections[index]
        if section["flags"] & SHF_STRINGS:
            data = section["data"] or b""
            end = data.find(b"\0", offset)
            return (end if end >= 0 else len(data)) - offset + 1
        return section["entsize"] or 1

    def string_at(self, index: int, offset: int) -> str:
        data = self.sections[index]["data"] or b""
        end = data.find(b"\0", offset)
        return data[offset : end if end >= 0 else len(data)].decode("utf-8", errors="replace")


class Graph:
    """Sections as nodes, relocations as edges, across every wled_fx object."""

    def __init__(self, objects: list[ObjectFile], kept: dict[tuple[str, str], int]):
        self.objects = {o.name: o for o in objects}
        self.kept = kept
        kept_by_section = collections.defaultdict(int)
        for (obj, section), size in kept.items():
            kept_by_section[section] += size
        self.kept_by_section = kept_by_section
        # A global symbol's defining section, for references from other objects.
        self.definitions = {}
        self.values = {}
        for o in objects:
            for symbol in o.symbols:
                if symbol["bind"] in ("STB_GLOBAL", "STB_WEAK") and isinstance(symbol["shndx"], int):
                    self.definitions.setdefault(symbol["name"], (o.name, symbol["shndx"]))
                    self.values[(o.name, symbol["name"])] = symbol["value"]
        self.edges = collections.defaultdict(set)
        self.size = {}
        self.where = {}
        for o in objects:
            for index, section in enumerate(o.sections):
                if not section["flags"] & SHF_ALLOC or o.is_merge(index):
                    continue
                node = self.node(o, index)
                self.size[node] = self.section_size(o, index)
                self.where[node] = (o.name, section["name"])
                for offset, sym_index, addend in o.relocations.get(index, ()):
                    target = self.target(o, sym_index, addend)
                    if target is not None and target != node:
                        self.edges[node].add(target)

    def node(self, o: ObjectFile, index: int):
        """Global sections are one node however many objects carry a copy."""
        name = o.sections[index]["name"]
        if index in o.global_sections:
            return ("G", name)
        return (o.name, name)

    def section_size(self, o: ObjectFile, index: int) -> int:
        name = o.sections[index]["name"]
        if index in o.global_sections:
            return self.kept_by_section.get(name, 0)
        return self.kept.get((o.name, name), 0)

    def target(self, o: ObjectFile, sym_index: int, addend: int):
        symbol = o.symbols[sym_index]
        shndx = symbol["shndx"]
        owner = o
        if shndx == "SHN_UNDEF":
            found = self.definitions.get(symbol["name"])
            if found is None:
                return None  # outside the component: libc, ESPHome, IDF
            owner, shndx = self.objects[found[0]], found[1]
            offset = self.values[(owner.name, symbol["name"])] + addend
        elif isinstance(shndx, int):
            offset = symbol["value"] + addend
        else:
            return None
        if not owner.sections[shndx]["flags"] & SHF_ALLOC:
            return None
        if owner.is_merge(shndx):
            atom = (owner.name, owner.sections[shndx]["name"], offset)
            if atom not in self.size:
                self.size[atom] = owner.atom_size(shndx, offset)
                self.where[atom] = (owner.name, owner.sections[shndx]["name"])
            return atom
        return self.node(owner, shndx)

    def reach(self, roots, blocked=frozenset()):
        seen = set()
        stack = [r for r in roots if r not in blocked]
        while stack:
            node = stack.pop()
            if node in seen:
                continue
            seen.add(node)
            for nxt in self.edges.get(node, ()):
                if nxt not in seen and nxt not in blocked:
                    stack.append(nxt)
        return seen


_MANGLED_PART = re.compile(r"(\d+)")


def short_function_name(section: str) -> str:
    """.text._ZN7esphome7wled_fx12_GLOBAL__N_113mode_2DmatrixERNS0_7SegmentE -> mode_2Dmatrix"""
    mangled = section.split(".", 2)[-1]
    if not mangled.startswith("_ZN"):
        return mangled
    i, parts = 3, []
    while i < len(mangled) and mangled[i] != "E":
        if mangled[i] == "L":
            i += 1
            continue
        match = _MANGLED_PART.match(mangled, i)
        if not match:
            break
        length = int(match.group(1))
        start = match.end()
        parts.append(mangled[start : start + length])
        i = start + length
    return parts[-1] if parts else mangled


def find_build_files(build: pathlib.Path):
    maps = [p for p in build.rglob("*.map") if "bootloader" not in p.parts]
    if not maps:
        sys.exit(f"effect_costs: no linker map under {build}")
    map_path = max(maps, key=lambda p: p.stat().st_size)
    objects = sorted(
        p
        for p in build.rglob("*")
        if p.suffix in (".obj", ".o")
        and "wled_fx" in p.parts
        and p.is_file()
    )
    if not objects:
        sys.exit(f"effect_costs: no wled_fx object files under {build}")
    return map_path, objects


def esphome_version_of(build: pathlib.Path) -> str | None:
    for candidate in (build / "version.txt", build / "build_info.json"):
        if candidate.is_file():
            text = candidate.read_text(encoding="utf-8", errors="replace")
            match = re.search(r"\d{4}\.\d+\.\d+(?:[a-z]+\d+)?(?:-dev\w*)?", text)
            if match:
                return match.group(0)
    return None


def flash_attribution(map_path: pathlib.Path, object_paths: list[pathlib.Path]) -> dict:
    index = load_effect_index()
    flags_by_name = index.effect_flags(COMPONENT)

    objects = [ObjectFile(p) for p in object_paths]
    wanted = {o.name for o in objects}
    kept = parse_map(map_path, wanted)
    graph = Graph(objects, kept)

    # Effect roots and metadata, read from each ENTRIES table's relocations: entry
    # i is {const char *metadata, EffectFn fn}, eight bytes on a 32 bit target.
    effects = []
    meta_atoms = set()
    entry_sections = set()
    for o in objects:
        if not o.name.startswith("wf_effects_"):
            continue
        for sec_index, section in enumerate(o.sections):
            if "ENTRIES" not in section["name"] or not section["flags"] & SHF_ALLOC:
                continue
            entry_sections.add(graph.node(o, sec_index))
            by_offset = {}
            for offset, sym_index, addend in o.relocations.get(sec_index, ()):
                by_offset[offset] = graph.target(o, sym_index, addend)
            pointer = 4
            stride = 2 * pointer
            for start in range(0, section["size"], stride):
                meta_node = by_offset.get(start)
                fn_node = by_offset.get(start + pointer)
                if meta_node is None or fn_node is None or len(meta_node) != 3:
                    sys.exit(f"effect_costs: cannot read entry at {start} of {o.name} {section['name']}")
                owner = graph.objects[meta_node[0]]
                str_index = next(i for i, s in enumerate(owner.sections) if s["name"] == meta_node[1])
                metadata = owner.string_at(str_index, meta_node[2])
                name = metadata.split("@", 1)[0]
                meta_atoms.add(meta_node)
                effects.append(
                    {
                        "name": name,
                        "group": o.name.split(".")[0].replace("wf_effects_", ""),
                        "function": short_function_name(fn_node[1]),
                        "root": fn_node,
                        "meta": stride + graph.size[meta_node],
                        "flags": flags_by_name.get(name, 0),
                    }
                )

    # The engine: everything the front ends reach. Effect roots and the
    # registration tables are walls, so reaching the table does not make every
    # effect engine code.
    front_end_roots = [
        node
        for node, (obj, _) in graph.where.items()
        if not obj.startswith("wf_") and graph.size.get(node, 0) > 0 and len(node) == 2
    ]
    effect_roots = {e["root"] for e in effects}
    engine = graph.reach(front_end_roots, blocked=effect_roots | entry_sections)

    owners = collections.defaultdict(set)
    for number, effect in enumerate(effects):
        for node in graph.reach([effect["root"]], blocked=engine | entry_sections):
            owners[node].add(number)
    # An effect's own function stays its own even when another effect calls it.
    for number, effect in enumerate(effects):
        owners[effect["root"]] = {number}

    own = collections.Counter()
    shared = collections.Counter()
    ram = collections.Counter()
    shared_nodes = []
    for node, numbers in owners.items():
        size = graph.size.get(node, 0)
        if size == 0:
            continue
        section = graph.where[node][1]
        is_ram = section.startswith((".bss", ".data", ".dram"))
        if len(numbers) == 1:
            (number,) = numbers
            if is_ram:
                ram[number] += size
            if not section.startswith(".bss"):
                own[number] += size
        else:
            if not section.startswith(".bss"):
                for number in numbers:
                    shared[number] += size / len(numbers)
                shared_nodes.append(
                    (size, len(numbers), graph.where[node], sorted(effects[n]["name"] for n in numbers), sorted(numbers))
                )

    by_class = collections.Counter()
    for node, size in graph.size.items():
        if size == 0 or graph.where[node][1].startswith(".bss"):
            continue
        if node in engine:
            by_class["engine"] += size
        elif node in owners:
            by_class["own" if len(owners[node]) == 1 else "shared"] += size
        elif node in meta_atoms or node in entry_sections:
            by_class["meta"] += size
        else:
            by_class["other"] += size

    rows = []
    for number, effect in enumerate(effects):
        flash = own[number] + effect["meta"]
        rows.append(
            {
                "name": effect["name"],
                "group": effect["group"],
                "kind": kind_of(effect["flags"]),
                "flags": effect["flags"],
                "function": effect["function"],
                "own": own[number],
                "meta": effect["meta"],
                "flash": flash,
                "shared": round(shared[number]),
                "with_shared": round(flash + shared[number]),
                "ram": ram[number],
            }
        )
    shared_nodes.sort(reverse=True)
    return {
        "map": map_path.name,
        "objects": len(objects),
        "effects": rows,
        "classes": dict(by_class),
        "largest_shared": [
            {"bytes": size, "effects": count, "object": where[0], "section": where[1], "users": users[:6]}
            for size, count, where, users, _ in shared_nodes[:15]
        ],
        # Every shared node as [bytes, [effect indices]], for the totals check.
        "shared_nodes": [[size, numbers] for size, _, _, _, numbers in shared_nodes],
    }


# --- host bench -------------------------------------------------------------

# One 64x64 panel, two side by side, four as a 2x2 square, and two 128x64
# panels side by side. The last two are the 16384 pixel sizes: WLED's own limit
# on an ESP32-S3, and a width past the 255 WLED allows.
HOST_SIZES = ("64x64", "128x64", "128x128", "256x64")

_BENCH_LINE = re.compile(r"^\s*([0-9.]+)\s{2}(.+?)\s*$")


def run_bench(binary: str, size: str, frames: int, repeats: int) -> dict[str, float]:
    out = subprocess.run(
        [binary, "--bench", "--size", size, "--frames", str(frames), "--repeats", str(repeats)],
        check=True,
        capture_output=True,
        text=True,
    ).stdout
    results = {}
    started = False
    for line in out.splitlines():
        if line.startswith("# us per frame"):
            started = True
            continue
        if not started or not line.strip() or line.startswith("TOTAL"):
            continue
        match = _BENCH_LINE.match(line)
        if match:
            results[match.group(2)] = float(match.group(1))
    if not results:
        sys.exit(f"effect_costs: no bench lines from {binary} at {size}")
    return results


# --- panel tour -------------------------------------------------------------


def _get(host: str, path: str, timeout: float = 8.0):
    with urllib.request.urlopen(f"http://{host}/{path}", timeout=timeout) as response:
        return json.loads(response.read().decode("utf-8"))


def _post(host: str, path: str, timeout: float = 8.0):
    request = urllib.request.Request(f"http://{host}/{path}", data=b"", method="POST")
    with urllib.request.urlopen(request, timeout=timeout) as response:
        return response.status


def _quote(name: str) -> str:
    return urllib.parse.quote(name, safe="")


def _sensor(host: str, name: str):
    try:
        value = _get(host, f"sensor/{_quote(name)}").get("value")
    except Exception:  # noqa: BLE001 - a missing sensor is simply not recorded
        return None
    return value if isinstance(value, (int, float)) else None


def tour(args) -> dict:
    """Each option of the effect select for `settle` seconds, then the sensors."""
    host = args.host
    select = _get(host, f"select/{_quote(args.select)}?detail=all")
    options = select.get("option") or []
    if args.effects:
        wanted = [e.strip() for e in args.effects.split(",") if e.strip()]
        options = [o for o in options if o in wanted]
    if not options:
        sys.exit(f"effect_costs: select '{args.select}' on {host} has no options")
    results = {}
    for number, effect in enumerate(options, 1):
        _post(host, f"select/{_quote(args.select)}/set?option={_quote(effect)}")
        time.sleep(args.settle)
        row = {
            "fps": _sensor(host, args.fps),
            "render_us": _sensor(host, args.render) if args.render else None,
            "output_us": _sensor(host, args.output) if args.output else None,
        }
        results[effect] = row
        print(f"{number:3}/{len(options)} {effect:24} {row}", flush=True)
    return {
        "host": host,
        "settle_s": args.settle,
        "measured": datetime.datetime.now().astimezone().isoformat(timespec="minutes"),
        "effects": results,
    }


# --- totals check -----------------------------------------------------------


def totals(flash: dict, which: str) -> tuple[list[dict], str]:
    rows = flash["effects"]
    if which == "1d-only":
        chosen = [r for r in rows if not r["flags"] & FLAG_2D]
        label = f"the {len(chosen)} effects a matrix hides without include_1d_effects"
    elif which.startswith("all-but:"):
        keep = which.split(":", 1)[1]
        chosen = [r for r in rows if r["name"] != keep]
        label = f"all {len(chosen)} effects but {keep}"
    else:
        sys.exit(f"effect_costs: unknown set '{which}'")
    return chosen, label


# --- writing ----------------------------------------------------------------


def load_json(path: pathlib.Path) -> dict:
    if path.is_file():
        return json.loads(path.read_text(encoding="utf-8"))
    return {}


def merge(existing: dict, flash: dict | None, bench: dict | None, panels: dict[str, dict], source: dict) -> dict:
    out = {
        "about": (
            "Per-effect costs for wled_fx. Written by tools/effect_costs.py; "
            "docs/EFFECT-COSTS.md says what each column means."
        ),
        "flash_build": existing.get("flash_build"),
        "bench_run": existing.get("bench_run"),
        "panels": existing.get("panels", {}),
        "effects": {},
    }
    previous = {e["name"]: e for e in existing.get("effects", [])}
    if flash is not None:
        out["flash_build"] = {
            "config": "tools/effect_costs/matrix-s3.yaml",
            "esphome": source.get("esphome"),
            "built_on": flash.get("built_on"),
            "classes": flash["classes"],
            "largest_shared": flash["largest_shared"],
        }
        names = [r["name"] for r in flash["effects"]]
        flash_rows = {r["name"]: r for r in flash["effects"]}
    else:
        names = list(previous)
        flash_rows = {n: previous[n].get("flash_bytes", {}) for n in names}
    if bench is not None:
        # A run of some sizes keeps the other sizes' dates. `measured` is the
        # newest run's; `sizes` says which run each column came from.
        run = {k: v for k, v in bench.items() if k != "results"}
        sizes = dict((out["bench_run"] or {}).get("sizes") or {})
        if not sizes and out["bench_run"]:
            sizes = {size: out["bench_run"].get("measured") for size in ("64x64", "128x64")}
        for size in bench["results"]:
            sizes[size] = run.get("measured")
        run["sizes"] = {size: sizes[size] for size in HOST_SIZES if size in sizes}
        out["bench_run"] = run
    for key, panel in panels.items():
        out["panels"][key] = {k: v for k, v in panel.items() if k != "effects"}

    effects = []
    for name in names:
        row = previous.get(name, {"name": name})
        entry = {"name": name}
        f = flash_rows[name]
        if flash is not None:
            entry.update(
                group=f["group"],
                kind=f["kind"],
                function=f["function"],
                flash_bytes={k: f[k] for k in ("flash", "own", "meta", "shared", "with_shared", "ram")},
            )
        else:
            entry.update({k: row.get(k) for k in ("group", "kind", "function", "flash_bytes")})
        if bench is not None:
            host = dict(row.get("host_us") or {})
            host.update({size: bench["results"][size].get(name) for size in bench["results"]})
            entry["host_us"] = {size: host.get(size) for size in HOST_SIZES if size in host}
        else:
            entry["host_us"] = row.get("host_us")
        panel_rows = dict(row.get("panel") or {})
        for key, panel in panels.items():
            value = panel["effects"].get(name)
            if value is not None:
                panel_rows[key] = value
        entry["panel"] = panel_rows or None
        effects.append(entry)
    out["effects"] = effects
    return out


def _fmt(value, digits=0):
    if value is None:
        return ""
    if digits:
        return f"{value:,.{digits}f}"
    return f"{int(round(value)):,}"


def render_markdown(data: dict) -> str:
    build = data.get("flash_build") or {}
    bench = data.get("bench_run") or {}
    panels = data.get("panels") or {}
    effects = data["effects"]
    panel_keys = sorted(panels)
    lines = [
        "# What each effect costs",
        "",
        "Generated by `tools/effect_costs.py` from `docs/effect-costs.json`; do not edit by hand.",
        "Regenerate with the commands in the header of that script.",
        "",
        "## Columns",
        "",
        "- **Flash**: bytes an effect takes in the image, measured on an ESP32-S3 build of",
        "  `tools/effect_costs/matrix-s3.yaml` (all 223 effects, `optimize: speed`, the default),",
        f"  ESPHome {build.get('esphome') or 'unknown'}, built on {build.get('built_on') or 'unknown'} by CI."
        " Its own function, its literal pool, the helpers,",
        "  tables and strings only it reaches, its metadata string and its eight byte registry entry.",
        "  This is what an `effects:` allow-list gives back for leaving it out while the effects that",
        "  share its helpers stay in.",
        "- **+ shared**: its even share of the helpers two or more effects use. The column sums to",
        "  what all the effects cost together.",
        "- **Host 64x64 / 128x64 / 128x128 / 256x64**: microseconds a frame on the host simulator's bench",
        f"  (`tools/sim/bench.cpp`, {bench.get('frames', '?')} frames, best of {bench.get('repeats', '?')},"
        f" {bench.get('machine', 'unknown machine')}).",
        "  A desktop CPU, so read them as a ranking, not as device time; the panel columns are the device.",
        "  128x128 is four 64x64 panels and 256x64 two 128x64 panels side by side. No panel of either",
        "  size has been measured, so they have no panel column.",
    ]
    sizes = bench.get("sizes") or {}
    if len(set(sizes.values())) > 1:
        lines.append(
            "  Measured "
            + ", ".join(f"{size} on {date}" for size, date in sizes.items())
            + "."
        )
    for key in panel_keys:
        panel = panels[key]
        lines.append(
            f"- **Panel {key} fps**: {panel.get('description', '')} Frame clock 43.4 fps;"
            " blank where the panel's build does not carry the effect."
        )
    classes = build.get("classes") or {}
    if classes:
        total = sum(classes.values())
        lines += [
            "",
            "## Where the component's flash goes",
            "",
            "| Part | Bytes |",
            "|---|---:|",
            f"| Owned by one effect (functions, literals, private helpers and tables) | {_fmt(classes.get('own'))} |",
            f"| Shared between two or more effects | {_fmt(classes.get('shared'))} |",
            f"| Metadata strings and registry entries | {_fmt(classes.get('meta'))} |",
            f"| Engine: reached from the front ends, used whatever effects are built | {_fmt(classes.get('engine'))} |",
            f"| Other: reached from neither, such as the group tables | {_fmt(classes.get('other'))} |",
            f"| Total in the wled_fx objects | {_fmt(total)} |",
        ]
    lines += ["", "## Every effect", "", "Sorted by flash, largest first.", ""]
    header = "| Effect | Kind | Flash | + shared |" + "".join(f" Host {size} us |" for size in HOST_SIZES)
    rule = "|---|---|---:|---:|" + "---:|" * len(HOST_SIZES)
    for key in panel_keys:
        header += f" Panel {key} fps |"
        rule += "---:|"
    lines += [header, rule]

    def sort_key(e):
        fb = e.get("flash_bytes") or {}
        return (-(fb.get("flash") or 0), e["name"])

    for e in sorted(effects, key=sort_key):
        fb = e.get("flash_bytes") or {}
        host = e.get("host_us") or {}
        row = (
            f"| {e['name']} | {e.get('kind') or ''} | {_fmt(fb.get('flash'))} | {_fmt(fb.get('with_shared'))} |"
            + "".join(f" {_fmt(host.get(size), 1)} |" for size in HOST_SIZES)
        )
        for key in panel_keys:
            value = ((e.get("panel") or {}).get(key) or {}).get("fps")
            row += f" {_fmt(value, 1)} |"
        lines.append(row)
    shared = build.get("largest_shared") or []
    if shared:
        lines += [
            "",
            "## The largest shared helpers",
            "",
            "| Bytes | Effects | Section | Some of its users |",
            "|---:|---:|---|---|",
        ]
        for s in shared[:10]:
            lines.append(
                f"| {_fmt(s['bytes'])} | {s['effects']} | `{short_function_name(s['section'])}` ({s['object']})"
                f" | {', '.join(s['users'])} |"
            )
    return "\n".join(lines) + "\n"


# --- main -------------------------------------------------------------------


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n", 1)[0])
    sub = parser.add_subparsers(dest="command", required=True)

    p = sub.add_parser("flash", help="attribute flash to effects from a build")
    p.add_argument("--build", type=pathlib.Path, help="ESPHome build directory of the node")
    p.add_argument("--map", type=pathlib.Path, help="linker map, instead of finding it under --build")
    p.add_argument("--objects", type=pathlib.Path, help="folder of wled_fx object files")
    p.add_argument("--esphome", help="ESPHome version the build used, if --build cannot say")
    p.add_argument("--out", type=pathlib.Path, required=True)

    p = sub.add_parser("bench", help="host microseconds a frame at each of HOST_SIZES")
    p.add_argument("--binary", required=True)
    p.add_argument("--sizes", default=",".join(HOST_SIZES), help="comma separated, default every host size")
    p.add_argument("--frames", type=int, default=200)
    p.add_argument("--repeats", type=int, default=3)
    p.add_argument("--machine", default="")
    p.add_argument("--out", type=pathlib.Path, required=True)

    p = sub.add_parser("tour", help="fps for every effect a device's select offers")
    p.add_argument("--host", required=True)
    p.add_argument("--select", default="Effect")
    p.add_argument("--fps", default="Effect FPS")
    p.add_argument("--render", default="Effect Render Time")
    p.add_argument("--output", default="Effect Output Time")
    p.add_argument("--settle", type=float, default=25.0)
    p.add_argument("--effects", help="comma separated subset, default every option")
    p.add_argument("--out", type=pathlib.Path, required=True)

    p = sub.add_parser("totals", help="compare a set's attributed bytes with a measured delta")
    p.add_argument("--flash", type=pathlib.Path, required=True)
    p.add_argument("--set", required=True, help="1d-only, or all-but:<effect name>")
    p.add_argument("--delta", type=int, required=True)
    p.add_argument("--tolerance", type=float, default=5.0, help="percent")

    p = sub.add_parser("write", help="merge into docs/effect-costs.json and docs/EFFECT-COSTS.md")
    p.add_argument("--flash", type=pathlib.Path)
    p.add_argument("--bench", type=pathlib.Path)
    p.add_argument(
        "--panel",
        action="append",
        default=[],
        metavar="KEY=FILE",
        help="a tour's output under a column key such as 128x64; repeatable",
    )
    p.add_argument("--panel-description", action="append", default=[], metavar="KEY=TEXT")
    p.add_argument("--json", type=pathlib.Path, default=JSON_PATH)
    p.add_argument("--md", type=pathlib.Path, default=MD_PATH)

    p = sub.add_parser("check", help="fail if the committed flash columns are stale")
    p.add_argument("--flash", type=pathlib.Path, required=True)
    p.add_argument("--bytes", type=int, default=32, help="bytes a number may move without failing")
    p.add_argument("--percent", type=float, default=3.0, help="percent a number may move without failing")
    p.add_argument("--report-only", action="store_true", help="list what is stale and exit 0")
    p.add_argument("--json", type=pathlib.Path, default=JSON_PATH)
    p.add_argument("--md", type=pathlib.Path, default=MD_PATH)

    args = parser.parse_args()

    if args.command == "flash":
        if args.build:
            map_path, objects = find_build_files(args.build)
        else:
            map_path = args.map
            objects = sorted(p for p in args.objects.iterdir() if p.suffix in (".obj", ".o"))
        if args.map:
            map_path = args.map
        result = flash_attribution(map_path, objects)
        result["esphome"] = args.esphome or (esphome_version_of(args.build) if args.build else None)
        result["built_on"] = platform.system()
        args.out.write_text(json.dumps(result, indent=1) + "\n", encoding="utf-8")
        rows = result["effects"]
        print(
            f"{len(rows)} effects, {sum(r['flash'] for r in rows):,} B owned plus metadata, "
            f"{sum(r['with_shared'] for r in rows):,} B with shared helpers; classes {result['classes']}"
        )
        return 0

    if args.command == "bench":
        results = {}
        for size in args.sizes.split(","):
            if size not in HOST_SIZES:
                sys.exit(f"effect_costs: {size} is not one of {', '.join(HOST_SIZES)}")
            results[size] = run_bench(args.binary, size, args.frames, args.repeats)
            print(f"{size}: {len(results[size])} effects, mean {sum(results[size].values()) / len(results[size]):.1f} us")
        payload = {
            "frames": args.frames,
            "repeats": args.repeats,
            "machine": args.machine or None,
            "measured": datetime.date.today().isoformat(),
            "results": results,
        }
        args.out.write_text(json.dumps(payload, indent=1) + "\n", encoding="utf-8")
        return 0

    if args.command == "tour":
        result = tour(args)
        args.out.write_text(json.dumps(result, indent=1) + "\n", encoding="utf-8")
        return 0

    if args.command == "totals":
        flash = json.loads(args.flash.read_text(encoding="utf-8"))
        chosen, label = totals(flash, args.set)
        own = sum(r["flash"] for r in chosen)
        split = sum(r["with_shared"] for r in chosen)
        # What leaving the whole set out removes: each effect's own bytes, plus
        # the shared helpers whose every user is in the set. That is the figure
        # a two-compile delta measures, so it is the one that has to agree.
        # The two sums are printed for scale only: the Flash column leaves out
        # every helper two effects share even when both are in the set, and the
        # even split counts a part of helpers that effects outside it keep.
        indices = {i for i, r in enumerate(flash["effects"]) if r in chosen}
        closure = own + sum(size for size, users in flash["shared_nodes"] if set(users) <= indices)
        print(f"{label}, measured delta {args.delta:,} B")
        passed = True
        for title, value, gate in (
            ("set, shared helpers included", closure, True),
            ("sum of Flash", own, False),
            ("sum of Flash + shared", split, False),
        ):
            percent = 100.0 * (value - args.delta) / args.delta
            if gate:
                passed = abs(percent) <= args.tolerance
                verdict = ("within" if passed else "OUTSIDE") + f" {args.tolerance}%"
            else:
                verdict = "(for scale)"
            print(f"  {title:30} {value:>9,} B  {percent:+6.1f}%  {verdict}")
        return 0 if passed else 1

    if args.command == "write":
        existing = load_json(args.json)
        flash = json.loads(args.flash.read_text(encoding="utf-8")) if args.flash else None
        bench = json.loads(args.bench.read_text(encoding="utf-8")) if args.bench else None
        panels = {}
        descriptions = dict(item.split("=", 1) for item in args.panel_description)
        for item in args.panel:
            key, path = item.split("=", 1)
            panel = json.loads(pathlib.Path(path).read_text(encoding="utf-8"))
            if key in descriptions:
                panel["description"] = descriptions[key]
            panels[key] = panel
        source = {"esphome": flash.get("esphome")} if flash else {}
        data = merge(existing, flash, bench, panels, source)
        args.json.write_text(json.dumps(data, indent=1, ensure_ascii=False) + "\n", encoding="utf-8")
        args.md.write_text(render_markdown(data), encoding="utf-8")
        print(f"wrote {args.json} and {args.md}: {len(data['effects'])} effects")
        return 0

    if args.command == "check":
        committed = load_json(args.json)
        if not committed:
            print(f"{args.json} is missing")
            return 1
        flash = json.loads(args.flash.read_text(encoding="utf-8"))
        fresh = merge(committed, flash, None, {}, {"esphome": committed.get("flash_build", {}).get("esphome")})
        built_on = (committed.get("flash_build") or {}).get("built_on")
        problems, drift = [], []

        def compare(label: str, before: dict, after: dict, fields) -> None:
            # A change inside the tolerance is layout drift: the linker moves a
            # section a few bytes when unrelated code changes, and Windows and
            # Linux builds of the same source differ by a few bytes too. It is
            # reported, not failed. Anything bigger is a real change to the
            # effect and the table has to be rebuilt.
            for field in fields:
                a, b = (before or {}).get(field), (after or {}).get(field)
                if a == b:
                    continue
                if a is None or b is None:
                    problems.append(f"{label} {field}: committed {a} now {b}")
                    continue
                allowed = max(args.bytes, abs(a) * args.percent / 100)
                (problems if abs(b - a) > allowed else drift).append(
                    f"{label} {field}: committed {a} now {b} ({b - a:+d} B, allowed {allowed:.0f})"
                )

        old = {e["name"]: e for e in committed["effects"]}
        new = {e["name"]: e for e in fresh["effects"]}
        for name in sorted(set(old) | set(new)):
            if name not in old or name not in new:
                problems.append(f"{name}: {'new' if name in new else 'gone'}")
            else:
                before, after = old[name].get("flash_bytes") or {}, new[name].get("flash_bytes") or {}
                compare(name, before, after, sorted(set(before) | set(after)))
        old_classes = (committed.get("flash_build") or {}).get("classes") or {}
        new_classes = (fresh.get("flash_build") or {}).get("classes") or {}
        # Only the classes the effects make up are checked. The engine and
        # other rows are what the front ends cost whatever effects are built,
        # so a front end change moves them; each PR measures that with its own
        # compiles, and the rows are brought up to date the next time the
        # table is written.
        compare("classes", old_classes, new_classes, ("own", "shared", "meta"))
        for field in ("engine", "other"):
            if old_classes.get(field) != new_classes.get(field):
                drift.append(f"classes {field}: committed {old_classes.get(field)} now {new_classes.get(field)} (not checked)")
        if args.md.is_file() and args.md.read_text(encoding="utf-8") != render_markdown(committed):
            problems.append(f"{args.md} is not what {args.json} renders to")
        if drift:
            print(f"{len(drift)} changes inside the tolerance, not failed:")
            for line in drift[:40]:
                print("  " + line)
            if os.environ.get("GITHUB_ACTIONS"):
                print(f"::notice title=Effect cost table::{len(drift)} flash numbers moved inside the tolerance")
        if problems:
            print(f"{len(problems)} differences from {args.json}:")
            for line in problems[:40]:
                print("  " + line)
            print(
                "Regenerate from this run's flash.json in the effect-costs artifact: "
                "python tools/effect_costs.py write --flash flash.json\n"
                "Or before pushing, with the ESPHome version in docs/effect-costs.json: "
                "esphome compile tools/effect_costs/matrix-s3.yaml, then "
                "python tools/effect_costs.py flash --build tools/effect_costs/.esphome/build/wfx-costs-s3 --out flash.json, "
                "then the write command above"
            )
            if built_on and built_on != platform.system():
                print(
                    f"The committed table was built on {built_on} and this build on {platform.system()}. "
                    "The same compiler lays the image out a few bytes differently on each, so compare like with like."
                )
            if args.report_only:
                print("Reported only: the table is brought up to date before a release.")
                if os.environ.get("GITHUB_ACTIONS"):
                    print(
                        f"::notice title=Effect cost table::{len(problems)} numbers are out of date. "
                        "Nothing to do in this pull request, a maintainer updates the table before a release."
                    )
                return 0
            return 1
        print(f"{len(new)} effects, flash columns match {args.json} within the tolerance")
        return 0
    return 2


if __name__ == "__main__":
    sys.exit(main())
