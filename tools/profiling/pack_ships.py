"""Writes a private plugin with one landed test ship per modded bay in PackBays.json.

Each ship is a copy of a vanilla blueprint with only its landing bay swapped. A vanilla ship list then leads to the copy, so
the console can place it. The copies have no prebuilt cells, so the game puts them together itself, as it does for a ship
from the ship builder. The output holds data of the game and must not be shared.
"""

import argparse
import json
import mmap
import struct
import zlib
from collections.abc import Iterator
from pathlib import Path

NAME = "OSFPackBays.esm"
FIRST_ID = 0x800
MEDIUM, SMALL, COMPRESSED = 0x400, 0x100, 0x40000
PART = 36  # bytes per module of a blueprint: its form, 4 bytes, position, rotation, index


def fields(body: bytes) -> Iterator[tuple[bytes, bytes]]:
    pos, long_size = 0, None
    while pos < len(body):
        kind, size = struct.unpack_from("<4sH", body, pos)
        size = size if long_size is None else long_size
        value = body[pos + 6:pos + 6 + size]
        pos += 6 + size
        long_size = struct.unpack("<I", value)[0] if kind == b"XXXX" else None
        if kind != b"XXXX":
            yield kind, value


def pack_fields(items: list[tuple[bytes, bytes]]) -> bytes:
    out = bytearray()
    for kind, value in items:
        if len(value) > 0xFFFF:
            out += struct.pack("<4sHI", b"XXXX", 4, len(value)) + struct.pack("<4sH", kind, 0) + value
        else:
            out += struct.pack("<4sH", kind, len(value)) + value
    return bytes(out)


def pack_record(kind: bytes, form_id: int, version: int, items: list[tuple[bytes, bytes]], flags: int = 0) -> bytes:
    body = pack_fields(items)
    return struct.pack("<4sIIIIHH", kind, len(body), flags, form_id, 0, version, 0) + body


def pack_group(kind: bytes, records: list[bytes]) -> bytes:
    body = b"".join(records)
    return struct.pack("<4sI4sIII", b"GRUP", 24 + len(body), kind, 0, 0, 0) + body


def read_records(esm: Path, kinds: set[bytes]) -> Iterator[tuple[bytes, int, int, list[tuple[bytes, bytes]]]]:
    with esm.open("rb") as file, mmap.mmap(file.fileno(), 0, access=mmap.ACCESS_READ) as data:
        pos = 24 + struct.unpack_from("<I", data, 4)[0]
        while pos < len(data):
            _, group_size, label = struct.unpack_from("<4sI4s", data, pos)
            end, record = pos + group_size, pos + 24
            while label in kinds and record < end:
                kind, size, flags, form_id, _, version = struct.unpack_from("<4sIIIIH", data, record)
                body = data[record + 24:record + 24 + size]
                yield kind, form_id, version, list(fields(zlib.decompress(body[4:]) if flags & COMPRESSED else body))
                record += 24 + size
            pos = end


def read_header(esm: Path) -> tuple[int, list[str]]:
    with esm.open("rb") as file:
        size, flags = struct.unpack_from("<II", file.read(24), 4)
        return flags, [value.rstrip(b"\0").decode() for kind, value in fields(file.read(size)) if kind == b"MAST"]


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data", type=Path, required=True, help="the game's Data folder")
    parser.add_argument("--pack", type=Path, action="append", required=True, help="folder with a ship pack's plugin")
    parser.add_argument("--only", default="", help="names of the bays to use, comma separated")
    parser.add_argument("--out", type=Path, required=True)
    options = parser.parse_args()

    if absent := [str(folder) for folder in options.pack if not folder.is_dir()]:
        raise SystemExit(f"No such folder: {', '.join(absent)}")

    plan = json.loads(Path(__file__).with_name("PackBays.json").read_text("utf-8"))
    only = {name.strip() for name in options.only.split(",") if name.strip()}
    if unknown := only - {bay["name"] for bay in plan["bays"]}:
        raise SystemExit(f"No such bay: {', '.join(sorted(unknown))}")
    wanted = [bay for bay in plan["bays"] if not only or bay["name"] in only]

    # A plugin's own index counts only the masters of the same size class.
    masters, prefixes, needed = ["Starfield.esm"], {}, []
    counts = {"full": 1, "medium": 0, "small": 0}
    for plugin in dict.fromkeys(bay["plugin"] for bay in wanted):
        path = next((folder / plugin for folder in options.pack if (folder / plugin).is_file()), None)
        if not path:
            continue
        flags, of_pack = read_header(path)
        size = "small" if flags & SMALL else "medium" if flags & MEDIUM else "full"
        first, shift = {"full": (0, 24), "medium": (0xFD000000, 16), "small": (0xFE000000, 12)}[size]
        prefixes[plugin] = first | counts[size] << shift
        counts[size] += 1
        masters.append(plugin)
        needed += [name for name in [*of_pack, plugin] if name != "Starfield.esm" and name not in needed]
    bays = [bay for bay in wanted if bay["plugin"] in prefixes]
    if not bays:
        raise SystemExit("None of the packs is here.")

    ships = {int(ship["ship"], 16) for ship in plan["ships"].values()}
    blueprints, lists = {}, []
    for kind, form_id, version, items in read_records(options.data / "Starfield.esm", {b"GBFM", b"LVLB"}):
        if kind == b"GBFM" and form_id in ships:
            blueprints[form_id] = version, items
        elif kind == b"LVLB" and items[0][1].startswith(b"LShip_Vendor_"):
            names = [name for name, _ in items]
            if names.count(b"LVLO") == 1 and b"CTDA" not in names:  # a list with conditions may give no ship
                lists.append((form_id, version, items))

    if len(bays) > len(lists):
        raise SystemExit(f"The game has only {len(lists)} ship lists for {len(bays)} bays.")

    ship_records, list_records, result = [], [], []
    for number, bay in enumerate(bays):
        base = plan["ships"][bay["on"]]
        version, items = blueprints[int(base["ship"], 16)]
        form_id = counts["full"] << 24 | FIRST_ID + number
        old, new = int(base["bay"], 16), prefixes[bay["plugin"]] | int(bay["module"], 16)
        copy, swapped = [], 0
        for kind, value in items:
            if kind == b"EDID":
                value = f"OSFPackBay{number:02}\0".encode()
            elif kind == b"FULL":
                value = f"{bay['name']}\0".encode()
            elif kind == b"BUO4":
                parts = bytearray(value)
                for at in range(0, len(parts), PART):
                    if struct.unpack_from("<I", parts, at)[0] == old:
                        place = struct.unpack_from("<3f", parts, at + 8)
                        struct.pack_into("<I", parts, at, new)
                        struct.pack_into("<3f", parts, at + 8, *(a + b for a, b in zip(place, bay.get("move", (0, 0, 0)))))
                        swapped += 1
                value = bytes(parts)
            copy.append((kind, value))
        if swapped != 1:
            raise SystemExit(f"{bay['on']} has {swapped} of the bay to replace.")
        ship_records.append(pack_record(b"GBFM", form_id, version, copy))

        list_id, version, items = lists[number]
        items = [(kind, value[:4] + struct.pack("<I", form_id) + value[8:] if kind == b"LVLO" else value) for kind, value in items]
        list_records.append(pack_record(b"LVLB", list_id, version, items))
        result.append({
            "name": bay["name"], "list": f"{list_id:08X}", "base": f"{form_id & 0xFFFFFF:06X}", "opens": bay["opens"],
            "hatch": bay.get("hatch", False), "console": bay.get("console", ""),
        })

    header = [
        (b"HEDR", struct.pack("<fII", 0.96, len(ship_records) + len(list_records) + 2, FIRST_ID + len(bays))),
        (b"CNAM", b"OSF\0"),
        *((b"MAST", name.encode() + b"\0") for name in masters),
        (b"BNAM", b"Main\0"),
        (b"INCC", bytes(4)),
    ]
    options.out.mkdir(parents=True, exist_ok=True)
    (options.out / NAME).write_bytes(
        pack_record(b"TES4", 0, version, header, flags=1) + pack_group(b"GBFM", ship_records) + pack_group(b"LVLB", list_records))
    missing = [bay["name"] for bay in wanted if bay not in bays]
    print(json.dumps({"plugins": [*needed, NAME], "bays": result, "missing": missing}))


if __name__ == "__main__":
    main()
