"""Pair Whiterun residential glass with the corresponding street openings."""
from collections import defaultdict

import numpy as np

from FindWindows import bearing, placed, rotation


# A shared exterior (Amren and Uthgerd) and the tightly clustered Wind
# District houses cannot be assigned by distance to the nearest window.
SHELLS = {
    0x161EE: 0x6EB19,  # Pelagia Farm
    0x16204: 0x99F21,  # Chillfurrow Farm
    0x16207: 0x99F22,  # Battle-Born Farm
    0x165A0: 0x627AB,  # Stables
    0x165A7: 0x51926,  # Temple of Kynareth
    0x165A8: 0x2AC8C,  # Breezehome
    0x165AB: 0x5070C,  # Amren
    0x165AC: 0x21E84,  # Ysolda
    0x165AD: 0x21EB1,  # Heimskr
    0x165AE: 0x21E83,  # Olava
    0x165B1: 0x506DD,  # Carlotta
    0x165B5: 0x41247,  # Jorrvaskr
    0x36ED5: 0x28E18,  # Severio
    0x918D3: 0x5070C,  # Uthgerd
    0xDEBCD: 0xDEBF7,  # Drelas
}

EXTRA_SHELLS = {
    **SHELLS,
    0x165A3: 0x56AC0,  # Dragonsreach
    0x80C6A: 0x56AC2,  # Jarl's quarters
}

# Undo root yaw already replaced by the reference transform in the game.
# Child-node transforms and the placed reference rotation are preserved.
ROOT_TURNS = {
    # Whiterun
    0x3F8A5: -1, 0xA8949: 1, 0x74AB0: 2,
    # Solitude wall kits. Discovery.tsv preserves the NIF root rotation.
    # Rotate the survey about each placed wall pivot before fitting a facade.
    0x57033: -1, 0x570AF: -1, 0x5B382: 1, 0x5B38A: -1, 0x5B395: -1,
    0x5D749: -1, 0x5D757: -1, 0x5D758: -1, 0x5D75D: -1, 0x609CC: -1,
    0x63E2F: -1, 0x63E40: -1, 0x6ABB2: -1, 0x6D724: -1, 0x6E8F7: -1,
    0x73C4E: 1, 0x73C50: 1, 0x75BC8: 1, 0x75C40: 1,
}


def interior(row, ref):
    turn = rotation(0, 0, ROOT_TURNS.get(ref.base, 0)*np.pi/2)
    point = np.array([float(row[k]) for k in "xyz"])
    normal = turn @ np.array([float(row["nx"]), float(row["ny"]), 0.])
    return ref.xyz + turn @ (point-ref.xyz), normal / np.linalg.norm(normal)


def lancet(width, height):
    # Stay inside the shoulders of the paired pointed lights. The same inset
    # on both sides preserves the camera scale and the spacing of each pair.
    return "lancet", (width-3.)*.875, height*.875, 0.


def profile(w, h, outside):
    """Return the safe rectangle at the center of each measured kit pane."""
    if outside:
        if 35 < w < 37 and 64 < h < 66:
            return "temple", 32., 52., -4.
        if 56 < w < 62 and 35 < h < 37:
            return "shack", w-3.5, h-2.4, 0.
        if 21 < w < 23 and 88 < h < 90:
            return lancet(w, 61.)
        if 40 < w < 42 and 90 < h < 93:
            return "arch", w-3., 77., -3.
        if 38 < w < 42 and 133 < h < 135:
            return "hall", w-3., 122., -3.
    else:
        if 47 < w < 49 and 73 < h < 75:
            return "temple", 44., 60., -5.
        if 80 < w < 82 and 39 < h < 41:
            return "shack", w-4., h-3., 0.
        if 24 < w < 26 and 104 < h < 106:
            return lancet(w, 70.)
        if 58 < w < 59 and 127 < h < 128:
            return "arch", w-4., 108., -4.
        if 53 < w < 57 and 179 < h < 181:
            return "hall", w-4., 163., -4.
        if 52 < w < 54 and 488 < h < 490:
            return "castle", w-4., h-8., 0.
    return None


def severio_arch(pane, vertices, turn):
    """Fit only the six arches on Severio's house, in street coordinates."""
    if pane.texture != "wrwindows01.dds" or not 40 < pane.w < 42:
        return None
    # The rear glass is split where it bends under the crown. The main
    # patch is 79 units high. The crown, lip and angled piece belong to
    # this same window and must not become three extra openings.
    rear = pane.normal @ turn[:, 1] > .999
    if not (78 < pane.h < 81 if rear else 90 < pane.h < 93):
        return None
    delta = vertices - pane.center
    across = np.array([-pane.normal[1], pane.normal[0], 0.])
    depth = delta @ pane.normal
    arch = (abs(delta @ across) < 23) & (abs(depth) < 8) & (abs(delta[:, 2]) < 56)
    if not arch.any() or not 90 < np.ptp(delta[arch, 2]) < 93:
        raise ValueError("Missing glass at Severio's house")
    # The lower lip protrudes up to 2.77 units in front of the anchor.
    # Leave the same clearance over the shallower side windows as well.
    bias = depth[arch].max() + .75
    if not .9 < bias < 4:
        raise ValueError("Unexpected arch depth at Severio's house")
    return ("arch", pane.w - 3., 77., 1. if rear else -3.), bias


def matches(buildings, discovery):
    refs = buildings.world.refs
    rooms = defaultdict(list)
    for row in discovery:
        cell = int(row["cell"], 16)
        if cell in SHELLS and row["texture"] == "wrwindows01.dds":
            rooms[cell].append(row)
    occupied = set()
    for cell, rows in sorted(rooms.items()):
        shell = refs[SHELLS[cell]]
        faces = buildings.glass(buildings.world.meshes[shell.base])
        street = list(placed(faces, shell))
        shapes = [profile(p.w, p.h, True) for p in street]
        # The timber in WRHouseShack01 is separate from the glass. The
        # generic inset leaves a strip of the old painted window visible.
        if (cell in (0x165AC, 0x165AD, 0x165AE) and shell.base == 0x21EB2
                and not shell.modded and buildings.world.meshes[shell.base].lower()
                == r"architecture\whiterun\wrbuildings\wrhouseshack01.nif"):
            for i, pane in enumerate(street):
                if (shapes[i] and shapes[i][0] == "shack" and not pane.issues
                        and 60.53 < pane.w < 60.56 and 35.68 < pane.h < 35.71):
                    shapes[i] = ("shack", pane.w, pane.h, 0.)
        offsets = {}
        if cell == 0x36ED5 and shell.base == 0x28E17 and not shell.modded:
            turn = rotation(*shell.angles)
            _, glass = buildings.local(buildings.world.meshes[shell.base])
            vertices = glass @ turn.T * shell.scale + shell.xyz
            for index, pane in enumerate(street):
                fit = severio_arch(pane, vertices, turn)
                if fit:
                    shapes[index], offsets[index] = fit
        # Use relative order along each facade. Several interior kits stretch
        # the bay spacing, so independent nearest-neighbor matches would send
        # two room windows to the same pane or swap left and right.
        bays = defaultdict(list)
        for row in rows:
            spec = profile(float(row["w"]), float(row["h"]), False)
            if not spec:
                continue
            ref = refs[int(row["ref"], 16)]
            door = refs[int(row["door"], 16)]
            linked = refs[int(row["linked"], 16)]
            if (ref.cell != cell or ref.base != int(row["base"], 16) or door.cell != cell
                    or door.link != linked.fid or linked.link != door.fid
                    or not shell.world or linked.world != shell.world):
                raise ValueError(f"Invalid Whiterun reference chain at {row['ref']}")
            point, normal = interior(row, ref)
            turn = rotation(0, 0, bearing(door, linked)[0])
            direction = turn @ normal
            scale = .75 if spec[0] in ("hall", "temple") else .67
            expected = linked.xyz + turn @ (point-door.xyz)*scale
            candidates = []
            for index, pane in enumerate(street):
                outer = shapes[index]
                if not outer or outer[0] != spec[0] or pane.texture != row["texture"]:
                    continue
                if pane.normal @ direction < (.80 if spec[0] == "hall" else .97):
                    continue
                # The temple has 52 arched lower lights along four stepped
                # walls. The upper glass is a separate tier in the same kit.
                if spec[0] == "temple":
                    if abs(pane.center[2]-expected[2]) < 50:
                        candidates.append(index)
                elif np.linalg.norm(pane.center-expected) < {"shack": 70, "hall": 180}.get(spec[0], 520):
                    candidates.append(index)
            if candidates:
                if spec[0] in ("shack", "hall"):
                    candidates = [min(candidates, key=lambda i: np.linalg.norm(street[i].center-expected))]
                bays[tuple(candidates)].append((row, point, normal, expected, spec))
        for indices, bay in bays.items():
            if len(indices) != len(bay):
                # Never guess when one of the two kits lacks a companion.
                continue
            n = street[indices[0]].normal
            across = np.array([-n[1], n[0], 0.])
            ordered = sorted(indices, key=lambda i: street[i].center @ across)
            bay.sort(key=lambda e: e[3] @ across)
            for entry, i in zip(bay, ordered):
                yield opening(entry, shell, street[i], occupied, shapes[i], offsets.get(i))


def opening(entry, shell, pane, occupied, shape, bias):
    row, point, normal, expected, (kind, w, h, dz) = entry
    key = shell.fid, *pane.center.round(2)
    if key in occupied:
        raise ValueError(f"Double-booked exterior window at {row['ref']}")
    occupied.add(key)
    _, width, height, shift = shape
    inside = point - normal*1.15 + [0., 0., dz]
    result = dict(row, exteriorRef=f"{shell.fid:08X}", material="diamond", status="candidate",
                  exteriorW=f"{width:.7f}", exteriorH=f"{height:.7f}", exteriorDZ=f"{shift:.7f}",
                  scale=f"{height/h:.7f}", flags="ok",
                  residual=f"{np.linalg.norm(pane.center-expected):.2f}")
    if bias is not None:
        result["exteriorBias"] = f"{bias:.7f}"
    fields = "x y z nx ny w h X Y Z NX NY".split()
    values = (*inside, *normal[:2], w, h, *pane.center, *pane.normal[:2])
    result.update((k, f"{v:.7f}") for k, v in zip(fields, values, strict=True))
    return result
