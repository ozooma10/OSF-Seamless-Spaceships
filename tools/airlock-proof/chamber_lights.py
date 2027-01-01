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
VOLUME_PARITY_PATCH = "OSFAirlockVolumeParity.esm"
LIGHT_PARITY_PATCH = "OSFAirlockLightParity.esm"
ENVELOPE_PARITY_PATCH = "OSFAirlockEnvelopeParity.esm"
TRUE_DECK_PARITY_PATCH = "OSFAirlockTrueDeckParity.esm"
# Silent Runner's SMOD_Hab_Hope_Spine_A_INT (001E0501) sits at +0.2341447 m world
# above its true Havok deck at -0.9321731 m (+1.166318 m), whereas OSFDockedRoom.esm
# placed 000874 (Kit B) and 000823 (Chamber) at +1.1609 m calibrated to the -0.9269 m hover.
TRUE_DECK_LINING_Z = 1.166318
LINING_B = LOCAL | 0x874
LINING_ROOM = LOCAL | 0x823
# Expanded airlock PostEffectVolume envelope (half-extents & Z center) so 100% of
# the passage walls (±1.13 m) and foil ceiling (z ≈ 2.66..3.25 m) stay inside the
# local Priority-3 ReflectionProbe box instead of bleeding into host station probes.
ENVELOPE_HALF_EXTENTS = (1.65, 3.2, 1.9)
ENVELOPE_CENTER_Z = 1.40
# XVL2+0x24 flags bit 0 triggers AttachReflectionProbe (1.16.244.0 ID 63499) on PostEffectVolume.
XVL2_PROBE_FLAGS_OFFSET = 0x24
XVL2_REFLECTION_PROBE_BIT = 1
# XVL2+0x0C holds the FOGV form ID; +0x40 holds the fog volume blend weight (1.0 on stock fog volumes).
XVL2_FOGV_OFFSET = 0x0C
XVL2_FOG_WEIGHT_OFFSET = 0x40
FOG_NONE = struct.pack("<I", 0x00046F59)  # ATM_Fog_None
# Stock XEMP from MenuLightGen (00092C81). The Den has no explicit XEMP.
SHIP_CUBEMAP = b"data\\Textures\\Cubemaps\\Cell_ShipInteriorCube.dds\0"
# Live IBL fallback cubemap observed on both Silent Runner and The Den (SceneNodeDB+0x138).
SPACE_CUBEMAP = b"Data\\Textures\\Cubemaps\\Cell_SpaceCube.dds\0"
FLUSH = "397761C3BE427357B4B0A12BA45199EDF584E37C36E104DE4514FB33AA01C746"
LIGHTS = (LOCAL | 0x8B4, LOCAL | 0x8B5, LOCAL | 0x8B6)
ENDPOINT_LIGHTS = (
    (0x800, (LOCAL | 0x834, LOCAL | 0x835, LOCAL | 0x836)),
    (0x801, (LOCAL | 0x875, LOCAL | 0x876, LOCAL | 0x877)),
)
VOLUME = LOCAL | 0x8B7
ENDPOINT_VOLUMES = ((0x800, LOCAL | 0x837), (0x801, LOCAL | 0x878))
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


def _patch_volume_xvl2(effect: bytes, *, imgs_id: bytes | None = None, fog_none: bool = False,
                       reflection_probe: bool = False) -> bytes:
    if len(effect) != 85:
        raise ValueError("unexpected XVL2 length on airlock volume")
    if imgs_id is not None:
        effect = effect[:8] + imgs_id + effect[12:]
    if fog_none:
        effect = (
            effect[:XVL2_FOGV_OFFSET] + FOG_NONE + effect[XVL2_FOGV_OFFSET + 4:]
        )
        effect = (
            effect[:XVL2_FOG_WEIGHT_OFFSET]
            + struct.pack("<f", 1.0)
            + effect[XVL2_FOG_WEIGHT_OFFSET + 4:]
        )
    if reflection_probe:
        flags = struct.unpack_from("<I", effect, XVL2_PROBE_FLAGS_OFFSET)[0]
        if flags != 0:
            raise ValueError("expected zero XVL2 probe flags on control volume")
        effect = (
            effect[:XVL2_PROBE_FLAGS_OFFSET]
            + struct.pack("<I", flags | XVL2_REFLECTION_PROBE_BIT)
            + effect[XVL2_PROBE_FLAGS_OFFSET + 4:]
        )
    return effect


def _patch_volume_envelope(vol: dict[bytes, bytes]) -> None:
    vlms = vol[b"VLMS"]
    if len(vlms) != 96:
        raise ValueError("unexpected VLMS length on airlock volume")
    vol[b"VLMS"] = vlms[:-12] + struct.pack("<3f", *ENVELOPE_HALF_EXTENTS)
    pose = vol[b"DATA"]
    if len(pose) != 24:
        raise ValueError("unexpected DATA length on airlock volume")
    x, y, _, rx, ry, rz = struct.unpack("<6f", pose)
    vol[b"DATA"] = struct.pack("<6f", x, y, ENVELOPE_CENTER_Z, rx, ry, rz)


def _patch_lining_z(ref: dict[bytes, bytes], z: float) -> None:
    pose = ref[b"DATA"]
    if len(pose) != 24:
        raise ValueError("unexpected DATA length on airlock lining")
    x, y, _, rx, ry, rz = struct.unpack("<6f", pose)
    ref[b"DATA"] = struct.pack("<6f", x, y, z, rx, ry, rz)


def build_override(source, *, ship_cubemap=False, space_cubemap=False, exposure_ev2=False,
                   tonemap_refl=None, reflection_probe=False, combined_refl=None, combined_5k_refl=None,
                   volume_parity_refl=None, light_parity_refl=None, envelope_parity_refl=None,
                   true_deck_parity_refl=None):
    # Starfield and the full-sized fixture are masters 00 and 01, so the
    # chamber and overridden references retain their serialized form IDs.
    if hashlib.sha256(source).hexdigest().upper() != FLUSH:
        raise ValueError("expected the private Flush master")
    if sum(bool(x) for x in (
        ship_cubemap, space_cubemap, exposure_ev2, tonemap_refl is not None,
        reflection_probe, combined_refl is not None, combined_5k_refl is not None,
        volume_parity_refl is not None, light_parity_refl is not None,
        envelope_parity_refl is not None, true_deck_parity_refl is not None,
    )) > 1:
        raise ValueError("choose only one lighting control")
    rows = {form: items for _, form, items in records(source) if form is not None}
    room = LOCAL | ROOM
    refs = {}
    room_persistent = {}
    persistent_cells = []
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
        volume[b"XVL2"] = _patch_volume_xvl2(volume[b"XVL2"], imgs_id=EV2)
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
        volume[b"XVL2"] = _patch_volume_xvl2(volume[b"XVL2"], imgs_id=tonemap_id)
        refs[VOLUME] = volume
        next_object_id = (TONEMAP_FORM & 0xFFFFFF) + 1
    elif reflection_probe:
        # Enable only the ReflectionProbe flag bit (XVL2+0x24 |= 1) on the
        # chamber's existing PostEffectVolume 0008B7. Keep EV4, blackcube and 5k lights.
        volume = rows[VOLUME]
        volume[b"XVL2"] = _patch_volume_xvl2(volume[b"XVL2"], reflection_probe=True)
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
        volume[b"XVL2"] = _patch_volume_xvl2(volume[b"XVL2"], imgs_id=tonemap_id, reflection_probe=True)
        refs[VOLUME] = volume
        next_object_id = (TONEMAP_FORM & 0xFFFFFF) + 1
    elif (volume_parity_refl is not None or light_parity_refl is not None
          or envelope_parity_refl is not None or true_deck_parity_refl is not None):
        # Extend Combined5k to all three airlock PostEffectVolumes (Kit A 000837,
        # Kit B 000878, Room 0008B7) with identical Hable+Space LUT EV4 IMGS,
        # ATM_Fog_None (00046F59, weight 1.0) and local ReflectionProbe bit 0.
        # In light_parity / envelope_parity / true_deck_parity mode, also match
        # Kit A and Kit B's 3 passage lights to the chamber's 5k cool base (002997EA);
        # in envelope_parity / true_deck_parity mode, expand all three PostEffectVolume
        # envelopes to cover walls and ceiling; in true_deck_parity mode, also align
        # the 0x1E0501 lining (000874 and 000823) to +1.166318 m above the true deck.
        refl_bytes = (
            true_deck_parity_refl if true_deck_parity_refl is not None else
            envelope_parity_refl if envelope_parity_refl is not None else
            light_parity_refl if light_parity_refl is not None else
            volume_parity_refl
        )
        match_lights = light_parity_refl is not None or envelope_parity_refl is not None or true_deck_parity_refl is not None
        expand_envelope = envelope_parity_refl is not None or true_deck_parity_refl is not None
        align_true_deck = true_deck_parity_refl is not None
        imgs = pack_record(b"IMGS", TONEMAP_FORM, VERSION, [
            (b"EDID", b"OSFChamberTonemapEV4\0"),
            (b"REFL", refl_bytes),
        ])
        extra_groups = pack_group(b"IMGS", [imgs])
        tonemap_id = struct.pack("<I", TONEMAP_FORM)
        rows[room][b"XCIM"] = tonemap_id
        rows[room][b"XEMP"] = SPACE_CUBEMAP
        chamber_light_base = rows[LIGHTS[0]][b"NAME"]  # 002997EA (5k cool)
        endpoint_light_map = dict(ENDPOINT_LIGHTS)
        for cell_local, vol_form in ENDPOINT_VOLUMES:
            cell_refs = {}
            if align_true_deck and cell_local == 0x801:
                lining_b = dict(rows[LINING_B])
                _patch_lining_z(lining_b, TRUE_DECK_LINING_Z)
                cell_refs[LINING_B] = lining_b
            if match_lights:
                for light_form in endpoint_light_map[cell_local]:
                    litems = rows[light_form]
                    litems[b"NAME"] = chamber_light_base
                    cell_refs[light_form] = litems
            vol = rows[vol_form]
            vol[b"XVL2"] = _patch_volume_xvl2(
                vol[b"XVL2"], imgs_id=tonemap_id, fog_none=True, reflection_probe=True,
            )
            if expand_envelope:
                _patch_volume_envelope(vol)
            cell_refs[vol_form] = vol
            persistent_cells.append((cell_local, cell_refs))
        if align_true_deck:
            lining_room = dict(rows[LINING_ROOM])
            _patch_lining_z(lining_room, TRUE_DECK_LINING_Z)
            room_persistent[LINING_ROOM] = lining_room
        volume = rows[VOLUME]
        volume[b"XVL2"] = _patch_volume_xvl2(
            volume[b"XVL2"], imgs_id=tonemap_id, fog_none=True, reflection_probe=True,
        )
        if expand_envelope:
            _patch_volume_envelope(volume)
        refs[VOLUME] = volume
        next_object_id = (TONEMAP_FORM & 0xFFFFFF) + 1
    else:
        for form in LIGHTS:
            items = rows[form]
            items[b"NAME"] = rows[LOCAL | 0x835][b"NAME"]  # same 1k base as both endpoints
            refs[form] = items
    onam_ids = []
    cell_blocks = []
    for cell_local, cell_refs in persistent_cells:
        cid = LOCAL | cell_local
        body = b"".join(
            pack_record(b"REFR", form, VERSION, list(items.items()), flags=0x400)
            for form, items in cell_refs.items()
        )
        cell_children = group(cid, 6, group(cid, 8, body))
        cell_rec = pack_record(b"CELL", cid, VERSION, list(rows[cid].items()))
        cell_blocks.append(group(cell_local % 10, 2, group(cell_local // 10 % 10, 3, cell_rec + cell_children)))
        onam_ids.extend(cell_refs.keys())
    room_subgroups = b""
    if room_persistent:
        pbody = b"".join(
            pack_record(b"REFR", form, VERSION, list(items.items()), flags=0x400)
            for form, items in room_persistent.items()
        )
        room_subgroups += group(room, 8, pbody)
        onam_ids.extend(room_persistent.keys())
    if refs:
        body = b"".join(pack_record(b"REFR", form, VERSION, list(items.items())) for form, items in refs.items())
        room_subgroups += group(room, 9, body)
        onam_ids.extend(refs.keys())
    children = group(room, 6, room_subgroups) if room_subgroups else b""
    overrides = [(b"ONAM", struct.pack(f"<{len(onam_ids)}I", *onam_ids))] if onam_ids else []
    cell = pack_record(b"CELL", room, VERSION, list(rows[room].items()))
    cell_blocks.append(group(ROOM % 10, 2, group(ROOM // 10 % 10, 3, cell + children)))
    groups = extra_groups + pack_group(b"CELL", cell_blocks)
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
    control.add_argument("--volume-parity", action="store_true",
                         help="Apply identical Hable+Space LUT EV4, ATM_Fog_None and ReflectionProbe to Kit A, Kit B and Room volumes.")
    control.add_argument("--light-parity", action="store_true",
                         help="Extend --volume-parity by matching Kit A and Kit B's 3 passage lights to the chamber's 5k cool base (002997EA).")
    control.add_argument("--envelope-parity", action="store_true",
                         help="Extend --light-parity by expanding all three airlock PostEffectVolume boxes to enclose the walls and foil ceiling.")
    control.add_argument("--true-deck-parity", action="store_true",
                         help="Extend --envelope-parity by aligning 0x1E0501 lining (000874, 000823) to +1.166318 m above Silent Runner's true Havok deck.")
    parser.add_argument("--data", type=Path, default=Path(os.environ.get("STARFIELD_DATA", "")),
                        help="Path to Starfield Data folder containing Starfield.esm (required for --tonemap/--combined/--combined-5k/--volume-parity/--light-parity/--envelope-parity/--true-deck-parity).")
    args = parser.parse_args()
    tonemap_bytes = None
    if (args.tonemap or args.combined or args.combined_5k or args.volume_parity
            or args.light_parity or args.envelope_parity or args.true_deck_parity):
        master_esm = args.data / "Starfield.esm"
        if not master_esm.is_file():
            parser.error("--tonemap/--combined/--combined-5k/--volume-parity/--light-parity/--envelope-parity/--true-deck-parity requires --data or STARFIELD_DATA pointing to Starfield.esm")
        tonemap_bytes = build_tonemap_refl(master_esm)
    target_name = (
        TRUE_DECK_PARITY_PATCH if args.true_deck_parity else
        ENVELOPE_PARITY_PATCH if args.envelope_parity else
        LIGHT_PARITY_PATCH if args.light_parity else
        VOLUME_PARITY_PATCH if args.volume_parity else
        COMBINED_5K_PATCH if args.combined_5k else
        COMBINED_PATCH if args.combined else
        REFLECTION_PROBE_PATCH if args.reflection_probe else
        TONEMAP_PATCH if args.tonemap else
        EXPOSURE_PATCH if args.exposure_ev2 else
        SPACE_CUBEMAP_PATCH if args.space_cubemap else
        CUBEMAP_PATCH if args.ship_cubemap else
        PATCH
    )
    target_folder = OUTPUT.parent / "ship-edge" / "TrueDeck" if args.true_deck_parity else FOLDER
    target_folder.mkdir(parents=True, exist_ok=True)
    target = target_folder / target_name
    target.write_bytes(build_override(
        (FOLDER / MASTER).read_bytes(),
        ship_cubemap=args.ship_cubemap,
        space_cubemap=args.space_cubemap,
        exposure_ev2=args.exposure_ev2,
        tonemap_refl=tonemap_bytes if args.tonemap else None,
        reflection_probe=args.reflection_probe,
        combined_refl=tonemap_bytes if args.combined else None,
        combined_5k_refl=tonemap_bytes if args.combined_5k else None,
        volume_parity_refl=tonemap_bytes if args.volume_parity else None,
        light_parity_refl=tonemap_bytes if args.light_parity else None,
        envelope_parity_refl=tonemap_bytes if args.envelope_parity else None,
        true_deck_parity_refl=tonemap_bytes if args.true_deck_parity else None,
    ))
    print(f"Built {target} ({hashlib.sha256(target.read_bytes()).hexdigest().upper()})")
