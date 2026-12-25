#!/usr/bin/env python3
"""
Checks the source and the release files of OSF Seamless Spaceships:
  1. Every Address Library ID in src/ exists in the Address Library for 1.16.244.0, and the address in its comment is right.
  2. The settings file and src/Config.cpp know the same keys, with the same defaults.
  3. Everything a release needs is there.
It also lists every place that patches code or a table of the game.
"""

from __future__ import annotations

import argparse
import os
import re
import struct
import sys
from pathlib import Path


VLIB_NAME = "versionlib-1-16-244-0.bin"


def discover_vlib() -> Path | None:
    game_root = Path(
        os.environ.get("XSE_SF_GAME_PATH", r"C:\Program Files (x86)\Steam\steamapps\common\Starfield")
    )
    in_game = game_root / "Data" / "SFSE" / "Plugins" / VLIB_NAME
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
        "write_call": [],
        "write_branch": [],
        "write_vfunc": [],
        "WriteSafeData": [],
        "WriteSafe": [],
        "VirtualProtect": [],
    }
    prim_res = {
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


def audit_packaging(repo: Path) -> list[str]:
    needed = ("assets/OSF Seamless Spaceships.ini", "README.md", "LICENSE", "EXCEPTIONS")
    missing = [rel for rel in needed if not (repo / rel).is_file()]
    print(f"[Package] Release files: {len(needed) - len(missing)}/{len(needed)}")
    return [f"Required release file missing: {rel}" for rel in missing]


def main() -> int:
    parser = argparse.ArgumentParser(description="OSF Seamless Spaceships hygiene & AddrLib audit")
    parser.add_argument("--vlib", type=Path, default=None, help=f"Path to {VLIB_NAME}")
    args = parser.parse_args()

    repo = Path(__file__).resolve().parent.parent
    vlib_path = args.vlib or discover_vlib()
    if vlib_path is None or not vlib_path.is_file():
        print(f"ERROR: Could not locate {VLIB_NAME}; pass --vlib <path>", file=sys.stderr)
        return 2

    id_to_rva = load_vlib(vlib_path)

    all_errors: list[str] = []
    all_errors.extend(audit_addrlib(repo, id_to_rva))
    all_errors.extend(audit_ini_parity(repo))
    all_errors.extend(audit_packaging(repo))

    if all_errors:
        print("\nAUDIT FAILED:")
        for e in all_errors:
            print(f"  - {e}")
        return 1

    print("\nAUDIT PASSED: 0 errors across AddrLib bindings, INI parity, and packaging.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
