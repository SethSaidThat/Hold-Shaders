"""Map city windows to the glass on their actual outdoor building reference."""
from collections import defaultdict

import numpy as np

from CityWindows import ROOT_TURNS, interior
from FindWindows import bearing, placed, rotation


# Each key is an interior CELL. Several rooms can share one exterior REFR.
# Restrict the search to the owning building even when a neighboring facade
# is closer to the predicted spot (especially common on Solitude's high street).
SHELLS = {
    # Solitude, docks, stables and embassy
    0x161F7: 0xB11AE, 0x161E9: 0xB36E6, 0x70469: 0xB11B2,
    0x16A0D: 0x37F14, 0x16A08: 0x37F14, 0x16A05: 0x37F14,
    0x16A11: 0xA6E59, 0x16A0C: 0x3E710, 0x16A10: 0x493B5,
    0x37EE0: 0x8618E, 0x169FE: 0x8618E, 0x16A04: 0x801E3,
    0x16A0B: 0x37F12, 0x16A09: 0x90E57, 0x16A06: 0x37F10,
    0x16A0F: 0x49536, 0x16A07: 0x37F01, 0x16A0E: 0x493AB,
    0x7C98B: 0x7BC45, 0x7DCFC: 0x7BC8B, 0x6DAA0: 0x7F304,
    # Windhelm
    0x16784: 0x4B713, 0x7D033: 0x383C2, 0x1678B: 0x237FD,
    0x16787: 0x4B715, 0x16788: 0x4B715, 0x16789: 0x383AA,
    0x16778: 0x1ECFB, 0x1677D: 0x5DA33, 0x1677E: 0x5DA32,
    0x16774: 0xE2BCD, 0x16785: 0x58C78, 0x16779: 0x5DA38,
    0x1678C: 0x38452,
    # College of Winterhold and High Hrothgar
    0x13810: 0xCA6EA, 0xCAB92: 0xCA6EA, 0x1380E: 0xCA6EA,
    0xCAB91: 0xCA731, 0x1380F: 0xCA730, 0x87764: 0x8118D,
}

# Exterior buildings for room-side views without a one-to-one glass match.
# The Gray Quarter shares an origin across six meshes. Only section 04
# contains the jamb next to the New Gnisis Cornerclub entrance.
EXTRA_SHELLS = {
    0x1677C: 0x58ABF, 0x1677F: 0x1F046,
    0x16A00: 0x47A34, 0x16A02: 0x8E2E0,
    0x19454: 0x40F44, 0x213A0: 0x40F44, 0x71FFE: 0x40F44,
}

# Heights of the three rows of glass on the central College tower. Teleport
# landings for the upper stories have substantial vertical offsets.
TOWER = {0x1380E: -7394, 0x13810: -6738, 0xCAB92: -4882}


def opening(texture, w, h, irregular):
    """Return type, clear width, clear height and center offset up from mesh center.

    Bounds come from the wall kit's arch shoulders and sill. The remaining
    painted crown, bevel and tracery are left in the original NIF.
    """
    if texture == 'whwindowmaps.dds':
        if 17 < w < 46 and 32 < h < 74 and 1.5 < h/w < 2.15:
            return 'lancet', w*.78, h*.77, -h*.075
        if 49 < w < 105 and 45 < h < 110 and .83 < h/w < 1.10:
            return 'fan', w*.75, h*.65, -h*.125
        if not irregular and 22 < w < 43 and 82 < h < 242:
            return 'temple', w-4, h-6, 0
    elif texture in ('swindow01.dds', 'swindow02.dds'):
        if 37 < w < 55 and 75 < h < 111 and 1.88 < h/w < 2.15:
            return 'city', w*.74, h*.68, -h*.06
        if not irregular and 37 < w < 59 and 49 < h < 85:
            return 'city', w-5, h-6, 0
    elif texture == 'swindow03.dds':
        if not irregular and 65 < w < 67 and 145 < h < 152:
            return 'palace', w-6, h-8, 0
        if 55 < w < 62 and 99 < h < 105:
            return 'college', w*.54, h*.52, -h*.15
    elif texture in ('winterholdwindow01.dds', 'winterholdwindow02.dds') and abs(w-120) < 1:
        if abs(h-92) < 1:
            return 'arched', w*.72, h*.68, -h*.12
        if not irregular and 570 < h < 606:
            return 'tower', w-8, h-10, 0
    elif texture in ('hhwin01.dds', 'hhwin02.dds') and not irregular:
        if abs(w-32) < 1 and abs(h-128) < 1:
            return 'bay', w-4, h-6, 0


def fitted(row, inside, shell, pane, outside, distance):
    _, w, h, dz = inside
    _, W, H, offset = outside
    result = dict(row, status='candidate', material='clear', exteriorRef=f'{shell:08X}',
                  residual=f'{distance:.2f}')
    values = (float(row['x'])-1.15*float(row['nx']), float(row['y'])-1.15*float(row['ny']),
              float(row['z'])+dz, w, h, *pane.center, *pane.normal[:2], W, H, offset)
    names = 'x y z w h X Y Z NX NY exteriorW exteriorH exteriorDZ'.split()
    result.update((k, f'{v:.7f}') for k, v in zip(names, values))
    return result


def matches(buildings, discovery):
    """Assign each exterior light once, resolving shared facades as a group."""
    world = buildings.world
    groups = defaultdict(list)
    for row in discovery:
        cell = int(row['cell'], 16)
        if cell not in SHELLS or any(k in row['flags'] for k in
                                      ('plugin_review', 'tilted', 'sliver', 'one_way', 'short_landing')):
            continue
        # The High Hrothgar kit also uses hhwin01 for hearth and column trim.
        if row['texture'] == 'hhwin01.dds':
            continue
        inside = opening(row['texture'], float(row['w']), float(row['h']), 'irregular' in row['flags'])
        if inside:
            ref = world.refs[int(row['ref'], 16)]
            if ref.cell != cell or ref.base != int(row['base'], 16):
                raise ValueError(f"Unexpected wall reference {row['ref']}")
            if ref.base in ROOT_TURNS:
                point, normal = interior(row, ref)
                row = dict(row, **{k: f'{v:.7f}' for k, v in
                                  zip(('x', 'y', 'nx', 'ny'), (*point[:2], *normal[:2]))})
            groups[SHELLS[cell]].append((row, cell, inside))
    for fid, rows in groups.items():
        shell = world.refs.get(fid)
        if not shell or not shell.world or shell.modded:
            continue
        glass = defaultdict(list)
        for p in placed(buildings.glass(world.meshes[shell.base]), shell):
            if 'tilted' in p.issues:
                continue
            outer = opening(p.texture, p.w, p.h, 'irregular' in p.issues)
            if outer:
                glass[outer[0]].append((p, outer))
        proposals = []
        for index, (row, cell, inside) in enumerate(rows):
            door, link = (world.refs[int(row[k], 16)] for k in ('door', 'linked'))
            if door.cell != cell or link.world != shell.world or link.link != door.fid or door.link != link.fid:
                continue
            angle, issues = bearing(door, link)
            if issues:
                continue
            turn = rotation(0, 0, angle)
            outward = turn @ [float(row['nx']), float(row['ny']), 0]
            pos = np.array([float(row[k]) for k in 'xyz'])
            predicted = link.xyz + turn @ (pos-door.xyz)*float(row['scale'])
            # The inn's upper gallery is offset from the entrance. Align
            # the middle of its two lights with the pair above the street.
            # The pair spans 80 units outside and 288 inside.
            if cell == 0x16A0E and int(row['ref'], 16) in (0x60C1B, 0x60ADD):
                predicted += rotation(*shell.angles) @ [0., 309., 0.]
            for p, outer in glass[inside[0]]:
                facing = p.normal @ outward
                delta = p.center-predicted
                distance = np.linalg.norm(delta)
                if cell in TOWER:
                    if abs(p.center[2]-TOWER[cell]) > 1 or facing < .999 or distance > 510:
                        continue
                elif facing < .975 or distance > (290 if cell == 0x161E9 else 265) or abs(delta[2]) > 155:
                    continue
                ratio = (outer[1]/outer[2]) / (inside[1]/inside[2])
                if not .64 < ratio < 1.56:
                    continue
                score = distance + 50*abs(np.log(ratio)) + 300*(1-facing)
                proposals.append((score, index, p, outer, distance))
        seen, claimed = set(), []
        for score, index, pane, outer, distance in sorted(proposals, key=lambda item: item[0]):
            row, cell, inside = rows[index]
            # Brunwulf's roof has two identical kit pieces in the same place.
            key = cell, *(round(float(row[k]), 2) for k in 'xyz')
            if key in seen or any(np.linalg.norm(pane.center-q) < 3 for q in claimed):
                continue
            seen.add(key)
            claimed.append(pane.center)
            yield fitted(row, inside, fid, pane, outer, distance)
