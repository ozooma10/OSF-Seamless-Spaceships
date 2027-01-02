#!/usr/bin/env python3
"""
Checks the source and the release files of OSF Seamless Spaceships:
  1. Every Address Library ID in src/ exists in the Address Library for 1.16.244.0, and the address in its comment is right.
  2. The calls and table slots that src/EngineBindings.h names lead where their comments say, in Starfield.exe itself.
  3. Every form ID in src/ is the record of Starfield.esm that its comment names.
  4. The settings file and src/Config.cpp know the same keys, with the same defaults. So do the page in OSF Settings and
     src/SettingsMenu.cpp.
  5. Every language in assets/translations has the whole page and every text that src/HatchPrompt.cpp shows.
  6. Everything a release needs is there, with the models that the source and the optional plugin load.
  7. The optional plugin is what its builder makes from Starfield.esm.
It also lists every place that patches code or a table of the game.
"""

from __future__ import annotations

import argparse
import json
import mmap
import os
import re
import struct
import sys
import zlib
from pathlib import Path


VLIB_NAME = "versionlib-1-16-244-0.bin"
PLUGIN_NAME = "OSF Seamless Spaceships.esm"
AIRLOCK_PART = re.compile(r"\{ 0x([0-9A-F]+)u, \{ (-?[\d.]+)f, (-?[\d.]+)f, (-?[\d.]+)f \}, ([\w.-]+) \}")


GAME_ROOT = Path(os.environ.get("XSE_SF_GAME_PATH", r"C:\Program Files (x86)\Steam\steamapps\common\Starfield"))


def discover_vlib() -> Path | None:
    in_game = GAME_ROOT / "Data" / "SFSE" / "Plugins" / VLIB_NAME
    if in_game.is_file():
        return in_game
    mods_root = os.environ.get("XSE_SF_MODS_PATH")
    if mods_root:
        return next(iter(sorted(Path(mods_root).glob(f"*/SFSE/Plugins/{VLIB_NAME}"))), None)
    return None


def load_vlib(vlib_path: Path) -> dict[int, int]:
    """Parse SFSE Address Library v5 flat-array binary format -> {id: rva}."""
    with vlib_path.open("rb") as f:
        data = f.read()

    fmt_ver, maj, minor, patch, build = struct.unpack_from("<5I", data, 0)
    if fmt_ver == 5:
        exe_name = data[0x14:0x54].split(b"\x00", 1)[0].decode("utf-8", errors="replace")
        count = struct.unpack_from("<I", data, 0x5C)[0]
        arr = struct.unpack_from(f"<{count}I", data, 0x60)
        id_to_rva = {i: rva for i, rva in enumerate(arr) if rva != 0}
        print(
            f"[AddrLib] Loaded {vlib_path.name} (fmt=v5, {exe_name} {maj}.{minor}.{patch}.{build}, "
            f"{len(id_to_rva):,} non-zero IDs / {count:,} slots)"
        )
        return id_to_rva
    raise ValueError(f"Unsupported Address Library format version {fmt_ver} in {vlib_path}")


def audit_addrlib(repo: Path, id_to_rva: dict[int, int]) -> list[str]:
    errors: list[str] = []
    warnings: list[str] = []
    src_dir = repo / "src"

    const_id_re = re.compile(
        r"(?:inline\s+)?constexpr\s+(?:std::)?uint64_t\s+([A-Za-z0-9_]+)\s*=\s*(\d+)u?\s*;\s*(?://\s*(.*))?"
    )
    rel_id_lit_re = re.compile(r"REL::ID\s*\(\s*(\d+)u?\s*\)")
    rva_comment_re = re.compile(r"\bRVA\s+0x([0-9A-Fa-f]+)\b")

    unique_ids: dict[int, list[str]] = {}
    rva_mismatches: list[str] = []
    zero_ids: list[str] = []

    for path in sorted(src_dir.glob("*")):
        if path.suffix not in (".h", ".cpp"):
            continue
        lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
        in_ids_ns = False
        brace_depth = 0
        ids_depth = -1
        for lineno, line in enumerate(lines, 1):
            stripped = line.strip()
            if re.search(r"\bnamespace\s+[A-Za-z0-9_]*IDs\b", stripped):
                in_ids_ns = True
                ids_depth = brace_depth
            brace_depth += line.count("{") - line.count("}")
            if in_ids_ns and brace_depth <= ids_depth and "}" in line:
                in_ids_ns = False

            m = const_id_re.search(line)
            if m and (in_ids_ns or m.group(1).startswith("kId")):
                name, num_str, comment = m.group(1), m.group(2), m.group(3) or ""
                val = int(num_str)
                loc = f"{path.name}:{lineno} ({name})"
                if val == 0:
                    zero_ids.append(loc)
                else:
                    unique_ids.setdefault(val, []).append(loc)
                    if val in id_to_rva:
                        real_rva = id_to_rva[val]
                        cm = rva_comment_re.search(comment)
                        if cm:
                            doc_rva = int(cm.group(1), 16)
                            if doc_rva != real_rva:
                                rva_mismatches.append(
                                    f"  {loc}: ID {val} comment says RVA 0x{doc_rva:X}, "
                                    f"actual v21 RVA is 0x{real_rva:X}"
                                )

            code_only = line.split("//", 1)[0]
            for lm in rel_id_lit_re.finditer(code_only):
                val = int(lm.group(1))
                loc = f"{path.name}:{lineno} (literal REL::ID({val}))"
                if val == 0:
                    zero_ids.append(loc)
                else:
                    unique_ids.setdefault(val, []).append(loc)

    missing_ids = [i for i in sorted(unique_ids) if i not in id_to_rva]
    if zero_ids:
        errors.append(f"Found {len(zero_ids)} REL::ID(0) / ID=0 definitions:\n  " + "\n  ".join(zero_ids))
    if missing_ids:
        details = [f"ID {i} at {unique_ids[i][0]}" for i in missing_ids]
        errors.append(f"Found {len(missing_ids)} UNRESOLVED Address Library IDs:\n  " + "\n  ".join(details))
    if rva_mismatches:
        warnings.append(f"Found {len(rva_mismatches)} stale RVA comment(s):\n" + "\n".join(rva_mismatches))

    hook_counts = {
        "THook": [],
        "THookVFT": [],
        "write_call": [],
        "write_branch": [],
        "write_vfunc": [],
        "WriteSafeData": [],
        "WriteSafe": [],
        "VirtualProtect": [],
    }
    prim_res = {
        "THook": re.compile(r"\bREL::THook\s+\w+\{"),
        "THookVFT": re.compile(r"\bREL::THookVFT\s+\w+\{"),
        "write_call": re.compile(r"\bwrite_call\s*<"),
        "write_branch": re.compile(r"\bwrite_branch\s*<"),
        "write_vfunc": re.compile(r"\bwrite_vfunc\s*\("),
        "WriteSafeData": re.compile(r"REL::WriteSafeData\s*\("),
        "WriteSafe": re.compile(r"REL::(?:WriteSafe|safe_write|safe_fill)\s*\("),
        "VirtualProtect": re.compile(r"\bVirtualProtect\s*\("),
    }
    for path in sorted(src_dir.glob("*.cpp")):
        lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
        for lineno, line in enumerate(lines, 1):
            code = line.split("//", 1)[0]
            for kind, pat in prim_res.items():
                if pat.search(code):
                    hook_counts[kind].append(f"{path.name}:{lineno}: {code.strip()}")

    print(
        f"[AddrLib] Unique IDs audited: {len(unique_ids)} "
        f"(resolved={len(unique_ids) - len(missing_ids)}/{len(unique_ids)}, "
        f"zeroIds={len(zero_ids)}, rvaCommentMismatches={len(rva_mismatches)})"
    )
    print("[Hooks]   Primitive sites: " + ", ".join(f"{k}={len(v)}" for k, v in hook_counts.items()))
    for kind in ("WriteSafeData", "WriteSafe", "VirtualProtect", "write_branch"):
        if hook_counts[kind]:
            print(f"[Hooks]   {kind} sites:")
            for item in hook_counts[kind]:
                print(f"            {item}")
    if warnings:
        for w in warnings:
            print(f"[WARN]    {w}")
    return errors


class GameImage:
    """The sections of Starfield.exe, read by RVA."""

    def __init__(self, path: Path) -> None:
        self.data = path.read_bytes()
        pe = struct.unpack_from("<I", self.data, 0x3C)[0]
        count, optional_size = struct.unpack_from("<H12xH", self.data, pe + 6)
        self.base = struct.unpack_from("<Q", self.data, pe + 24 + 24)[0]
        table = pe + 24 + optional_size
        self.sections = [struct.unpack_from("<4I", self.data, table + 40 * i + 8) for i in range(count)]

    def unpack(self, fmt: str, rva: int) -> tuple:
        for _, start, size, file_offset in self.sections:
            if start <= rva and rva + struct.calcsize(fmt) <= start + size:
                return struct.unpack_from(fmt, self.data, file_offset + rva - start)
        raise ValueError(f"RVA 0x{rva:X} is not in the file")


def audit_targets(repo: Path, id_to_rva: dict[int, int], exe_path: Path) -> list[str]:
    offset_re = re.compile(
        r"constexpr std::(?:ptrdiff_t|size_t)\s+(k\w+) = (\w+);\s*(?://\s*(.*))?"
    )
    call_re = re.compile(r"ID (\d+) \+ (0x[0-9A-Fa-f]+) -> ID (\d+)\b")
    slot_re = re.compile(r"ID (\d+) slot (\d+) -> ID (\d+)\b")

    image = GameImage(exe_path)
    errors: list[str] = []
    calls = slots = 0
    source = (repo / "src" / "EngineBindings.h").read_text(encoding="utf-8")
    offsets = re.search(r"namespace Offsets\n    \{\n(.*?)\n    \}\n", source, re.S)[1]
    for name, value, comment in offset_re.findall(offsets):
        call, slot = call_re.search(comment), slot_re.search(comment)
        match = call or slot
        if not match:
            errors.append(f"{name}: no comment that says where it leads")
            continue
        place, target = int(match[1]), int(match[3])
        if int(value, 0) != int(match[2], 0):
            errors.append(f"{name} is {value}, but its comment says {match[2]}")
        elif place not in id_to_rva or target not in id_to_rva:
            errors.append(f"{name}: ID {place} or {target} is not in the Address Library")
        elif call:
            calls += 1
            site = id_to_rva[place] + int(value, 0)
            opcode, distance = image.unpack("<Bi", site)
            if opcode != 0xE8 or site + 5 + distance != id_to_rva[target]:
                errors.append(f"{name}: no call to ID {target} at RVA 0x{site:X}")
        else:
            slots += 1
            (entry,) = image.unpack("<Q", id_to_rva[place] + 8 * int(value, 0))
            if entry - image.base != id_to_rva[target]:
                errors.append(f"{name}: slot {value} of ID {place} holds RVA 0x{entry - image.base:X}, not ID {target}")

    print(f"[Targets] Compared with {exe_path.name}: calls={calls} slots={slots} mismatches={len(errors)}")
    return errors


def read_editor_ids(esm_path: Path, wanted: set[int]) -> dict[int, str]:
    """The editor IDs of those records of a master file that are no worlds and nothing placed in one or in a cell."""
    found: dict[int, str] = {}
    with esm_path.open("rb") as file, mmap.mmap(file.fileno(), 0, access=mmap.ACCESS_READ) as data:
        pos = 24 + struct.unpack_from("<I", data, 4)[0]
        while pos < len(data):
            _, group_size, label = struct.unpack_from("<4sI4s", data, pos)
            end = pos + group_size
            record = pos + 24
            while record < end and label != b"WRLD":
                kind, size, flags, form_id = struct.unpack_from("<4sIII", data, record)
                if kind == b"GRUP":  # a group has its type in place of the ID
                    is_block_of_cells = form_id in (2, 3)
                    record += 24 if is_block_of_cells else size  # the others hold what belongs to the record before them
                    continue
                if form_id in wanted:
                    body = data[record + 24:record + 24 + size]
                    if flags & 0x40000:
                        body = zlib.decompress(body[4:])
                    if body[:4] == b"EDID":  # always the first
                        found[form_id] = body[6:6 + struct.unpack_from("<H", body, 4)[0]].rstrip(b"\0").decode()
                record += 24 + size
            pos = end
    return found


def audit_forms(repo: Path, esm_path: Path) -> list[str]:
    form_re = re.compile(r"\b0x(00[0-9A-Fa-f]{6})u?\b")
    no_form = 0x00FFFFFF  # what physics uses for "no body"

    named: list[tuple[str, int, str]] = []
    for path in sorted((repo / "src").glob("*.[ch]*")):
        for lineno, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
            code, _, comment = line.partition("//")
            name = re.match(r"\s*([\w-]*)", comment)[1]
            named += [(f"{path.name}:{lineno}", int(m[1], 16), name) for m in form_re.finditer(code) if int(m[1], 16) != no_form]

    editor_ids = read_editor_ids(esm_path, {form_id for _, form_id, _ in named})
    errors = [f"{place}: 0x{form_id:08X} is {editor_ids.get(form_id, 'no record')}, but its comment says '{name}'"
              for place, form_id, name in named if editor_ids.get(form_id) != name]
    print(f"[Forms]   Compared with {esm_path.name}: form IDs={len(named)} mismatches={len(errors)}")
    return errors


def audit_ini_parity(repo: Path) -> list[str]:
    errors: list[str] = []
    ini_path = repo / "assets" / "OSF Seamless Spaceships.ini"
    cfg_cpp = repo / "src" / "Config.cpp"

    ini_keys: dict[str, tuple[str, str, int]] = {}
    dup_ini_keys: list[str] = []
    for lineno, raw in enumerate(ini_path.read_text(encoding="utf-8").splitlines(), 1):
        line = re.split(r"[;#]", raw, maxsplit=1)[0].strip()
        if not line or (line.startswith("[") and line.endswith("]")):
            continue
        if "=" in line:
            k, v = [p.strip() for p in line.split("=", 1)]
            kl = k.lower()
            if kl in ini_keys:
                dup_ini_keys.append(f"{k} (line {lineno}, first at line {ini_keys[kl][2]})")
            ini_keys[kl] = (k, v, lineno)

    cpp_text = cfg_cpp.read_text(encoding="utf-8")
    load_start = cpp_text.find("void ParseConfigStream(")
    load_end = cpp_text.find("ConfigManager& ConfigManager::GetSingleton()")
    load_body = cpp_text[load_start:load_end]

    cond_re = re.compile(r"(?m)^[ \t]*(?:}\s*else\s+)?if\s*\(([^)]*key\s*==[^)]*)\)")
    key_lit_re = re.compile(r'key\s*==\s*"([a-z0-9_]+)"')

    parsed_groups: list[list[str]] = []
    all_cpp_keys: set[str] = set()
    for cm in cond_re.finditer(load_body):
        keys_in_cond = key_lit_re.findall(cm.group(1))
        if keys_in_cond:
            parsed_groups.append(keys_in_cond)
            all_cpp_keys.update(keys_in_cond)

    missing_from_ini = [" / ".join(grp) for grp in parsed_groups if not any(k in ini_keys for k in grp)]
    dead_in_ini = [f"{orig_k} (line {lineno})" for kl, (orig_k, _, lineno) in sorted(ini_keys.items()) if kl not in all_cpp_keys]

    struct_field_defaults: dict[str, str] = {}
    field_re = re.compile(
        r"^\s*(?:bool|float|double|std::uint32_t|std::int32_t)\s+([A-Za-z0-9_]+)\s*\{\s*([^}]+?)\s*\}\s*;"
    )
    for hdr in (repo / "src" / "Config.h", repo / "src" / "ShipPolicy.h", repo / "src" / "DoorwayMath.h"):
        if not hdr.is_file():
            continue
        cur_struct = ""
        for raw in hdr.read_text(encoding="utf-8").splitlines():
            sm = re.match(r"^\s*struct\s+([A-Za-z0-9_]+Config)\b", raw)
            if sm:
                cur_struct = sm.group(1)
                continue
            if cur_struct and raw.strip() == "};":
                cur_struct = ""
                continue
            if cur_struct:
                fm = field_re.match(raw)
                if fm:
                    struct_field_defaults[f"{cur_struct}.{fm.group(1)}"] = fm.group(2).strip()

    sub_struct_map = {
        "": "RuntimeConfig",
        "ship": "ShipTransitionConfig",
        "walkThrough": "WalkThroughConfig",
    }

    def norm_val(raw_v: str) -> str | None:
        v = raw_v.strip()
        if v in ("true", "1"):
            return "1.0000"
        if v in ("false", "0"):
            return "0.0000"
        v = re.sub(r"[uUfF]+$", "", v)
        try:
            return f"{float(v):.4f}"
        except ValueError:
            return None

    default_mismatches: list[str] = []
    assign_re = re.compile(r"cfg\.(?:([A-Za-z0-9_]+)\.)?([A-Za-z0-9_]+)\s*=")
    cond_matches = list(cond_re.finditer(load_body))
    checked_defaults = 0
    for idx, cm in enumerate(cond_matches):
        cond_keys = key_lit_re.findall(cm.group(1))
        body_start = cm.end()
        body_end = cond_matches[idx + 1].start() if (idx + 1 < len(cond_matches)) else len(load_body)
        body_txt = load_body[body_start:body_end]
        am = assign_re.search(body_txt)
        if not am:
            continue
        sub = am.group(1) or ""
        fld = am.group(2)
        st = sub_struct_map.get(sub)
        if not st or f"{st}.{fld}" not in struct_field_defaults:
            continue
        cpp_raw = struct_field_defaults[f"{st}.{fld}"]
        cpp_norm = norm_val(cpp_raw)
        for ck in cond_keys:
            if ck in ini_keys:
                orig_k, ini_v, lineno = ini_keys[ck]
                ini_norm = norm_val(ini_v)
                if cpp_norm is not None and ini_norm is not None:
                    checked_defaults += 1
                    if cpp_norm != ini_norm:
                        default_mismatches.append(f"  {orig_k} (line {lineno}): INI={ini_v} vs C++ {st}.{fld}={cpp_raw}")

    print(
        f"[INI]     Shipped keys: {len(ini_keys)} | C++ parser groups: {len(parsed_groups)} "
        f"(checked {checked_defaults} default values, mismatches={len(default_mismatches)})"
    )
    if dup_ini_keys:
        errors.append("Duplicate keys in shipped INI:\n  " + "\n  ".join(dup_ini_keys))
    if missing_from_ini:
        errors.append("C++ Config.cpp keys missing from shipped INI:\n  " + "\n  ".join(missing_from_ini))
    if dead_in_ini:
        errors.append("Dead/unparsed keys in shipped INI:\n  " + "\n  ".join(dead_in_ini))
    if default_mismatches:
        errors.append("INI default value mismatches vs C++ structs:\n" + "\n".join(default_mismatches))
    return errors


def audit_menu_parity(repo: Path) -> list[str]:
    page = json.loads((repo / "assets" / "settings" / "seamlessspaceships.json").read_text(encoding="utf-8"))
    in_page = {row["key"]: row["default"] for rows in page["groups"].values() for row in rows}
    code = (repo / "src" / "SettingsMenu.cpp").read_text(encoding="utf-8")
    defaults = {name: value == "true" for name, value in re.findall(r"bool (\w+)\{ (true|false) \};", code)}
    in_code = {key: defaults[field] for key, field in re.findall(r'Read\("(\w+)", choices\.(\w+)\)', code)}

    print(f"[Menu]    Settings in the page: {len(in_page)} | read by the source: {len(in_code)}")
    return [f"Menu page and SettingsMenu.cpp differ: {key} page={in_page.get(key)} source={in_code.get(key)}"
            for key in sorted(in_page.keys() | in_code.keys()) if in_page.get(key) != in_code.get(key)]


def audit_translations(repo: Path) -> list[str]:
    """OSF Settings shows whatever a file lacks in English, and only logs what it does not know."""
    page = json.loads((repo / "assets" / "settings" / "seamlessspaceships.json").read_text(encoding="utf-8"))
    prompts = dict(re.findall(r'Translate\("(\w+)", "([^"]+)"\)', (repo / "src" / "HatchPrompt.cpp").read_text(encoding="utf-8")))
    files = {path.parent.name: path for path in (repo / "assets" / "translations").glob("*/seamlessspaceships.json")}

    rows = {row["key"]: row for group in page["groups"].values() for row in group}
    expected = {"version", "description", *(f"groups/{group}/label" for group in page["groups"]),
                *(f"settings/{key}/{field}" for key, row in rows.items() for field in ("label", "hint", "disabledHint") if field in row),
                *(f"text/{key}" for key in prompts)}

    def flatten(value: object, path: str = "") -> dict[str, object]:
        if not isinstance(value, dict):
            return {path: value}
        return {name: text for key, child in value.items() for name, text in flatten(child, f"{path}/{key}" if path else key).items()}

    errors: list[str] = []
    pages = {"en": {f"settings/{key}/{field}": text for key, row in rows.items() for field, text in row.items() if isinstance(text, str)}
             | {f"text/{key}": text for key, text in prompts.items()}}
    for code, path in sorted(files.items()):
        texts = pages[code] = flatten(json.loads(path.read_text(encoding="utf-8")))
        errors += [f"Translation {code}: missing or unknown field {name}" for name in sorted(expected ^ texts.keys())]
        errors += [f"Translation {code}: {name} is no single line of text" for name, text in texts.items()
                   if name != "version" and (not isinstance(text, str) or not text.strip() or "\n" in text)]
    for code, texts in pages.items():
        # The page quotes a prompt and one of its own labels.
        if (prompt := texts.get("text/jumpThrough", "")) not in texts.get("settings/jumpPrompt/label", ""):
            errors.append(f"Translation {code}: the label of jumpPrompt does not name the prompt '{prompt}'")
        errors += [f"Translation {code}: the disabled hint of {key} does not name the label of ladderClimb" for key in ("autoClimb", "jumpPrompt")
                   if texts.get("settings/ladderClimb/label", "") not in texts.get(f"settings/{key}/disabledHint", "")]

    print(f"[Texts]   Translations: {len(files)} with {len(expected) - 1} texts each, {len(prompts)} of them prompts")
    return errors


def audit_packaging(repo: Path) -> list[str]:
    needed = ("assets/OSF Seamless Spaceships.ini", f"assets/{PLUGIN_NAME}", "assets/settings/seamlessspaceships.json", "README.md", "LICENSE", "EXCEPTIONS")
    missing = [rel for rel in needed if not (repo / rel).is_file()]
    print(f"[Package] Release files: {len(needed) - len(missing)}/{len(needed)}")
    return [f"Required release file missing: {rel}" for rel in missing]


def audit_models(repo: Path) -> list[str]:
    """Every model the source or the plugin loads is there with its geometry, and nothing is there that neither uses."""
    sources = "".join(path.read_text(encoding="utf-8") for path in sorted((repo / "src").glob("*.[ch]*")))
    wanted = set(re.findall(r'"(meshes/osfseamlessspaceships/[^"]+\.nif)"', sources))
    plugin = (repo / "assets" / PLUGIN_NAME).read_bytes()
    wanted |= {f"meshes/{name.decode().lower()}".replace("\\", "/") for name in re.findall(rb"OSFSeamlessSpaceships\\[\w]+\.nif", plugin)}
    models = {path.relative_to(repo / "assets").as_posix().lower(): path for path in (repo / "assets" / "Meshes").rglob("*.nif")}
    geometry = {f"{path.parent.name}/{path.stem}" for path in (repo / "assets" / "Geometries").rglob("*.mesh")}

    errors = [f"Model is not in assets: {name}" for name in sorted(wanted - models.keys())]
    errors += [f"Nothing loads this model: {name}" for name in sorted(models.keys() - wanted)]
    used: set[str] = set()
    for name, path in sorted(models.items()):
        refs = {b"/".join(ref).decode() for ref in re.findall(rb"([0-9a-f]{20})\\([0-9a-f]{20})", path.read_bytes())}
        used |= refs
        if not refs & geometry:  # it can use some of the game's own as well
            errors.append(f"Model has no geometry in assets: {name}")
    errors += [f"No model uses this geometry: {name}" for name in sorted(geometry - used)]
    print(f"[Models]  Loaded by the source or the plugin: {len(wanted)} | in assets: {len(models)} with {len(geometry)} geometry files")
    return errors


def audit_plugin(repo: Path, esm_path: Path) -> list[str]:
    """The optional plugin is what its builder makes, and the game's own forms it uses are what the builder takes them for."""
    sys.path.insert(0, str(repo / "tools" / "authoring"))
    import build_airlock_plugin as builder

    data = (repo / "assets" / PLUGIN_NAME).read_bytes()
    errors = [] if data == builder.build(esm_path) else [f"{PLUGIN_NAME} is not what tools/authoring/build_airlock_plugin.py makes"]
    bases = {struct.unpack("<I", values[b"NAME"])[0] for kind, _, _, values in builder.walk(data) if kind == b"REFR"}
    stock = {base for base in bases if base < builder.OWN}
    missing = stock - read_editor_ids(esm_path, stock).keys()
    errors += [f"{PLUGIN_NAME} places 0x{base:08X}, which {esm_path.name} does not have" for base in sorted(missing)]

    policy = (repo / "src" / "DockedAirlockPolicy.h").read_text(encoding="utf-8")
    lists = [re.search(rf"{name} = std::to_array<AirlockPart>\(\{{(.*?)\}}\);", policy, re.S) for name in ("kShipParts", "kStationParts")]
    yaws = {"0.0f": 0.0, "kQuarterTurn": builder.QUARTER, "-kQuarterTurn": -builder.QUARTER}
    for side, rows in enumerate(lists):
        placed = {ref.id: (ref.x, ref.y, ref.z, ref.yaw) for ref in builder.kit(side)}
        coded = {int(m[1], 16): (float(m[2]), float(m[3]), float(m[4]), yaws[m[5]]) for m in AIRLOCK_PART.finditer(rows[1])} if rows else {}
        if coded != placed:
            errors.append(f"DockedAirlockPolicy.h has other parts for side {side} than {PLUGIN_NAME}: "
                          f"{sorted(hex(i) for i in coded.keys() | placed.keys() if coded.get(i) != placed.get(i))}")
    for name, ids in (("kFileName", PLUGIN_NAME), ("kHoldingCells", (builder.SHIP_KIT, builder.STATION_KIT)), ("kChamber", (builder.CHAMBER,)),
                      ("kOuterDoors", (builder.SHIP_DOOR, builder.STATION_DOOR)),
                      ("kInnerDoors", (builder.CHAMBER_SHIP_DOOR, builder.CHAMBER_STATION_DOOR))):
        value = re.search(rf"\b{name}(?:{{| = )([^;]*);", policy)
        found = value and (value[1].strip('"') if isinstance(ids, str) else tuple(int(i, 16) for i in re.findall(r"0x([0-9A-F]+)u", value[1])))
        if found != ids:
            errors.append(f"DockedAirlockPolicy.h has another {name} than {PLUGIN_NAME}")
    print(f"[Plugin]  {PLUGIN_NAME}: {len(data)} bytes, {len(stock)} of the game's own forms placed, compared with DockedAirlockPolicy.h")
    return errors


def main() -> int:
    parser = argparse.ArgumentParser(description="OSF Seamless Spaceships hygiene & AddrLib audit")
    parser.add_argument("--vlib", type=Path, default=None, help=f"Path to {VLIB_NAME}")
    parser.add_argument("--exe", type=Path, default=GAME_ROOT / "Starfield.exe", help="Path to Starfield.exe 1.16.244.0")
    parser.add_argument("--esm", type=Path, default=GAME_ROOT / "Data" / "Starfield.esm", help="Path to Starfield.esm")
    args = parser.parse_args()

    repo = Path(__file__).resolve().parent.parent
    vlib_path = args.vlib or discover_vlib()
    if vlib_path is None or not vlib_path.is_file():
        print(f"ERROR: Could not locate {VLIB_NAME}; pass --vlib <path>", file=sys.stderr)
        return 2
    if not args.exe.is_file():
        print("ERROR: Could not locate Starfield.exe; pass --exe <path>", file=sys.stderr)
        return 2
    if not args.esm.is_file():
        print("ERROR: Could not locate Starfield.esm; pass --esm <path>", file=sys.stderr)
        return 2

    id_to_rva = load_vlib(vlib_path)

    all_errors: list[str] = []
    all_errors.extend(audit_addrlib(repo, id_to_rva))
    all_errors.extend(audit_targets(repo, id_to_rva, args.exe))
    all_errors.extend(audit_forms(repo, args.esm))
    all_errors.extend(audit_ini_parity(repo))
    all_errors.extend(audit_menu_parity(repo))
    all_errors.extend(audit_translations(repo))
    all_errors.extend(audit_packaging(repo))
    all_errors.extend(audit_models(repo))
    all_errors.extend(audit_plugin(repo, args.esm))

    if all_errors:
        print("\nAUDIT FAILED:")
        for e in all_errors:
            print(f"  - {e}")
        return 1

    print("\nAUDIT PASSED: 0 errors across AddrLib bindings, call targets, form IDs, INI and menu parity, translations, and packaging.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
