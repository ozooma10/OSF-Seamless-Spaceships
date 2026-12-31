"""Build one local Flush control for chamber lights, cubemap, exposure, tonemap+LUT or reflection probe."""

import argparse
import hashlib
import os
import struct
from pathlib import Path

from transition_room import LOCAL, OUTPUT, ROOM, VERSION, group, records
from pack_ships import pack_group, pack_record, read_records

FOLDER = OUTPUT.parent / "ship-edge" / "Flush"
MASTER = "OSFDockedRoom.esm"
PATCH = "OSFChamberLights.esm"
CUBEMAP_PATCH = "OSFChamberCubemap.esm"
SPACE_CUBEMAP_PATCH = "OSFChamberSpaceCube.esm"
EXPOSURE_PATCH = "OSFChamberEV2.esm"
TONEMAP_PATCH = "OSFChamberTonemap.esm"
REFLECTION_PROBE_PATCH = "OSFChamberReflectionProbe.esm"
COMBINED_PATCH = "OSFChamberCombined.esm"
COMBINED_5K_PATCH = "OSFChamberCombined5k.esm"
# XVL2+0x24 flags bit 0 triggers AttachReflectionProbe (1.16.244.0 ID 63499) on PostEffectVolume.
XVL2_PROBE_FLAGS_OFFSET = 0x24
XVL2_REFLECTION_PROBE_BIT = 1
# Stock XEMP from MenuLightGen (00092C81). The Den has no explicit XEMP.
SHIP_CUBEMAP = b"data\\Textures\\Cubemaps\\Cell_ShipInteriorCube.dds\0"
# Live IBL fallback cubemap observed on both Silent Runner and The Den (SceneNodeDB+0x138).
SPACE_CUBEMAP = b"Data\\Textures\\Cubemaps\\Cell_SpaceCube.dds\0"
FLUSH = "397761C3BE427357B4B0A12BA45199EDF584E37C36E104DE4514FB33AA01C746"
LIGHTS = (LOCAL | 0x8B4, LOCAL | 0x8B5, LOCAL | 0x8B6)
VOLUME = LOCAL | 0x8B7
EV2 = struct.pack("<I", 0x0003605E)  # LGT_LUT_Int_NoLut_Ev2
TONEMAP_FORM = (2 << 24) | 0x805  # Local IMGS in master-index-2 override ESM
EV4_IMGS = 0x0007CCC9
GALAXY_IMGS = 0x0009A68A


def build_tonemap_refl(master_esm: Path) -> bytes:
    """Patch only LUT and ToneMappingSettings from 0009A68A onto 0007CCC9's REFL."""
    presets = {form: dict(items)[b"REFL"] for _, form, _, items in read_records(master_esm, {b"IMGS"})
               if form in (EV4_IMGS, GALAXY_IMGS)}
    if len(presets) != 2:
        raise ValueError("missing stock IMGS 0007CCC9 or 0009A68A in Starfield.esm")
    ev4, gal = presets[EV4_IMGS], presets[GALAXY_IMGS]
    objt_pos = 4704
    if ev4[:objt_pos + 4] != gal[:objt_pos + 4] or ev4[objt_pos:objt_pos + 4] != b"OBJT":
        raise ValueError("unexpected REFL header or OBJT framing")
    ev4_objt_len = struct.unpack_from("<I", ev4, objt_pos + 4)[0]
    gal_objt_len = struct.unpack_from("<I", gal, objt_pos + 4)[0]
    ev4_user_pos = objt_pos + 8 + ev4_objt_len
    gal_user_pos = objt_pos + 8 + gal_objt_len
    if ev4[ev4_user_pos:ev4_user_pos + 4] != b"USER" or ev4[ev4_user_pos:] != gal[gal_user_pos:]:
        raise ValueError("unexpected REFL USER/LIST tail")

    # 1. ColorGradingTextureName: empty string -> Effects\LUTs\LGT_LUT_Space_curve.dds
    lut_before = b"\x00\x00\x80?\x00\x01\x00\x00\x00\x00\x80?\x0f\x00DOF_FRONT_BACK\x00"
    lut_after = b"\x00\x00\x80?\x00\x25\x00Effects\\LUTs\\LGT_LUT_Space_curve.dds\x00\x00\x00\x80?\x0f\x00DOF_FRONT_BACK\x00"
    if ev4.count(lut_before) != 1 or gal.count(lut_after) != 1:
        raise ValueError("unexpected ColorGradingTextureName bytes in stock IMGS")

    # 2. OverrideToneMapping + ToneMappingSettings (right before trailing \x00USER)
    tm_anchor = b"\x00\x00\x80?\x00\x00\x80?\x00\x01"
    ev4_tm_start = ev4.index(tm_anchor + b"\x00\x0e\x00ACESReference\x00")
    gal_tm_start = gal.index(tm_anchor + b"\x01\x06\x00Hable\x00")
    ev4_tm_block = ev4[ev4_tm_start:ev4_user_pos]
    gal_tm_block = gal[gal_tm_start:gal_user_pos]
    if not ev4_tm_block.endswith(b"\x00") or not gal_tm_block.endswith(b"\x00"):
        raise ValueError("unexpected ToneMappingSettings termination")

    patched = ev4.replace(lut_before, lut_after, 1)
    if patched.count(ev4_tm_block) != 1:
        raise ValueError("unexpected ToneMappingSettings anchor in 0007CCC9")
    patched = patched.replace(ev4_tm_block, gal_tm_block, 1)
    new_objt_len = ev4_objt_len + (len(patched) - len(ev4))
    patched = patched[:objt_pos + 4] + struct.pack("<I", new_objt_len) + patched[objt_pos + 8:]
    new_user_pos = objt_pos + 8 + new_objt_len
    if patched[new_user_pos:new_user_pos + 4] != b"USER" or patched[new_user_pos:] != ev4[ev4_user_pos:]:
        raise ValueError("REFL OBJT chunk size verification failed")
    return patched


def build_override(source, *, ship_cubemap=False, space_cubemap=False, exposure_ev2=False,
                   tonemap_refl=None, reflection_probe=False, combined_refl=None, combined_5k_refl=None):
    # Starfield and the full-sized fixture are masters 00 and 01, so the
    # chamber and overridden references retain their serialized form IDs.
    if hashlib.sha256(source).hexdigest().upper() != FLUSH:
        raise ValueError("expected the private Flush master")
    if sum(bool(x) for x in (
        ship_cubemap, space_cubemap, exposure_ev2, tonemap_refl is not None,
        reflection_probe, combined_refl is not None, combined_5k_refl is not None,
    )) > 1:
        raise ValueError("choose only one lighting control")
    rows = {form: items for _, form, items in records(source) if form is not None}
    room = LOCAL | ROOM
    refs = {}
    extra_groups = b""
    next_object_id = 0x800
    if ship_cubemap:
        rows[room][b"XEMP"] = SHIP_CUBEMAP
    elif space_cubemap:
        rows[room][b"XEMP"] = SPACE_CUBEMAP
    elif exposure_ev2:
        # The chamber and its post-effect volume both select the same
        # fixed exposure. Leave the two endpoint volumes on EV4.
        rows[room][b"XCIM"] = EV2
        volume = rows[VOLUME]
        effect = volume[b"XVL2"]
        volume[b"XVL2"] = effect[:8] + EV2 + effect[12:]
        refs[VOLUME] = volume
    elif tonemap_refl is not None:
        # Clone 0007CCC9 with only Hable tonemapper and LGT_LUT_Space_curve.dds
        # patched in, applied only to the chamber cell and its volume.
        imgs = pack_record(b"IMGS", TONEMAP_FORM, VERSION, [
            (b"EDID", b"OSFChamberTonemapEV4\0"),
            (b"REFL", tonemap_refl),
        ])
        extra_groups = pack_group(b"IMGS", [imgs])
        tonemap_id = struct.pack("<I", TONEMAP_FORM)
        rows[room][b"XCIM"] = tonemap_id
        volume = rows[VOLUME]
        effect = volume[b"XVL2"]
        volume[b"XVL2"] = effect[:8] + tonemap_id + effect[12:]
        refs[VOLUME] = volume
        next_object_id = (TONEMAP_FORM & 0xFFFFFF) + 1
    elif reflection_probe:
        # Enable only the ReflectionProbe flag bit (XVL2+0x24 |= 1) on the
        # chamber's existing PostEffectVolume 0008B7. Keep EV4, blackcube and 5k lights.
        volume = rows[VOLUME]
        effect = volume[b"XVL2"]
        if len(effect) != 85:
            raise ValueError("unexpected XVL2 length on chamber volume")
        flags = struct.unpack_from("<I", effect, XVL2_PROBE_FLAGS_OFFSET)[0]
        if flags != 0:
            raise ValueError("expected zero XVL2 probe flags on chamber control volume")
        volume[b"XVL2"] = (
            effect[:XVL2_PROBE_FLAGS_OFFSET]
            + struct.pack("<I", flags | XVL2_REFLECTION_PROBE_BIT)
            + effect[XVL2_PROBE_FLAGS_OFFSET + 4:]
        )
        refs[VOLUME] = volume
    elif combined_refl is not None or combined_5k_refl is not None:
        # Combine Hable + Space LUT (02000805), Cell_SpaceCube.dds XEMP, and
        # ReflectionProbe bit 0 on chamber volume 0008B7, either matching the
        # endpoints' 1k passage lights (combined_refl) or keeping the chamber's
        # original 5k lights (combined_5k_refl).
        refl_bytes = combined_refl if combined_refl is not None else combined_5k_refl
        imgs = pack_record(b"IMGS", TONEMAP_FORM, VERSION, [
            (b"EDID", b"OSFChamberTonemapEV4\0"),
            (b"REFL", refl_bytes),
        ])
        extra_groups = pack_group(b"IMGS", [imgs])
        tonemap_id = struct.pack("<I", TONEMAP_FORM)
        rows[room][b"XCIM"] = tonemap_id
        rows[room][b"XEMP"] = SPACE_CUBEMAP
        if combined_refl is not None:
            for form in LIGHTS:
                items = rows[form]
                items[b"NAME"] = rows[LOCAL | 0x835][b"NAME"]
                refs[form] = items
        volume = rows[VOLUME]
        effect = volume[b"XVL2"]
        if len(effect) != 85:
            raise ValueError("unexpected XVL2 length on chamber volume")
        flags = struct.unpack_from("<I", effect, XVL2_PROBE_FLAGS_OFFSET)[0]
        if flags != 0:
            raise ValueError("expected zero XVL2 probe flags on chamber control volume")
        effect = effect[:8] + tonemap_id + effect[12:]
        effect = (
            effect[:XVL2_PROBE_FLAGS_OFFSET]
            + struct.pack("<I", flags | XVL2_REFLECTION_PROBE_BIT)
            + effect[XVL2_PROBE_FLAGS_OFFSET + 4:]
        )
        volume[b"XVL2"] = effect
        refs[VOLUME] = volume
        next_object_id = (TONEMAP_FORM & 0xFFFFFF) + 1
    else:
        for form in LIGHTS:
            items = rows[form]
            items[b"NAME"] = rows[LOCAL | 0x835][b"NAME"]  # same 1k base as both endpoints
            refs[form] = items
    children = b""
    overrides = []
    if refs:
        body = b"".join(pack_record(b"REFR", form, VERSION, list(items.items())) for form, items in refs.items())
        children = group(room, 6, group(room, 9, body))
        overrides.append((b"ONAM", struct.pack(f"<{len(refs)}I", *refs)))
    cell = pack_record(b"CELL", room, VERSION, list(rows[room].items()))
    block = group(ROOM % 10, 2, group(ROOM // 10 % 10, 3, cell + children))
    groups = extra_groups + pack_group(b"CELL", [block])
    header = pack_record(b"TES4", 0, VERSION, [
        (b"HEDR", struct.pack("<fII", .96, len(list(records(groups))), next_object_id)),
        (b"CNAM", b"OSF\0"),
        (b"MAST", b"Starfield.esm\0"),
        (b"MAST", MASTER.encode() + b"\0"),
        *overrides,
        (b"BNAM", b"Main\0"),
        (b"INCC", bytes(4)),
    ], flags=1)
    return header + groups


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    control = parser.add_mutually_exclusive_group()
    control.add_argument("--ship-cubemap", action="store_true", help="Change only XEMP. Keep the original 5k lights.")
    control.add_argument("--space-cubemap", action="store_true",
                         help="Change only XEMP to Cell_SpaceCube.dds. Keep original 5k lights and EV4.")
    control.add_argument("--exposure-ev2", action="store_true", help="Change only the chamber's fixed EV4 to EV2.")
    control.add_argument("--tonemap", action="store_true",
                         help="Change only the chamber's tonemapper (Hable) and 3D LUT (Space_curve) at fixed EV4.")
    control.add_argument("--reflection-probe", action="store_true",
                         help="Enable only the ReflectionProbe bit (XVL2+0x24=1) on chamber volume 0008B7.")
    control.add_argument("--combined", action="store_true",
                         help="Combine Hable+Space LUT, Cell_SpaceCube.dds, 1k lights and ReflectionProbe in the chamber.")
    control.add_argument("--combined-5k", action="store_true",
                         help="Combine Hable+Space LUT, Cell_SpaceCube.dds and ReflectionProbe while keeping original 5k chamber lights.")
    parser.add_argument("--data", type=Path, default=Path(os.environ.get("STARFIELD_DATA", "")),
                        help="Path to Starfield Data folder containing Starfield.esm (required for --tonemap/--combined/--combined-5k).")
    args = parser.parse_args()
    tonemap_bytes = None
    if args.tonemap or args.combined or args.combined_5k:
        master_esm = args.data / "Starfield.esm"
        if not master_esm.is_file():
            parser.error("--tonemap/--combined/--combined-5k requires --data or STARFIELD_DATA pointing to Starfield.esm")
        tonemap_bytes = build_tonemap_refl(master_esm)
    target_name = (
        COMBINED_5K_PATCH if args.combined_5k else
        COMBINED_PATCH if args.combined else
        REFLECTION_PROBE_PATCH if args.reflection_probe else
        TONEMAP_PATCH if args.tonemap else
        EXPOSURE_PATCH if args.exposure_ev2 else
        SPACE_CUBEMAP_PATCH if args.space_cubemap else
        CUBEMAP_PATCH if args.ship_cubemap else
        PATCH
    )
    target = FOLDER / target_name
    target.write_bytes(build_override(
        (FOLDER / MASTER).read_bytes(),
        ship_cubemap=args.ship_cubemap,
        space_cubemap=args.space_cubemap,
        exposure_ev2=args.exposure_ev2,
        tonemap_refl=tonemap_bytes if args.tonemap else None,
        reflection_probe=args.reflection_probe,
        combined_refl=tonemap_bytes if args.combined else None,
        combined_5k_refl=tonemap_bytes if args.combined_5k else None,
    ))
    print(f"Built {target} ({hashlib.sha256(target.read_bytes()).hexdigest().upper()})")
