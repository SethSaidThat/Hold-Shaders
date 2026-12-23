"""Hearthfire homesteads. Match only the wall variants actually built on a lot."""
from collections import defaultdict

import numpy as np

from FindWindows import placed, rotation
from WindowShelter import KEY


# IDs are in the canonical master order used by the table generator.
HOMES = (0x03002FEC, 0x03011CB3, 0x03016A56)  # Lakeview, Windstad, Heljarchen
FRONT = 0x00094193
STARTER, ENTRY = 0x03003207, 0x03003208
SMALL, VESTIBULE, HALL = 0x03003205, 0x03003206, 0x03003CB9
LEFT, RIGHT, BACK = 0x030031FF, 0x030031F4, 0x03003CBC
WINGS = {0x03003200: LEFT, 0x030031F6: RIGHT, 0x03003CBD: BACK}
# Flat-roofed side rooms close only the lower windows. The upper hall
# looks over the deck. Tall side wings close both floors. The narrower
# tower sits between the two bays and leaves both sightlines clear.
DECKS = {0x030031FC: LEFT, 0x030031FE: RIGHT}
LOWER = {0x0300314A, 0x0300314B, 0x0300314E, 0x0300314F}
# Two floors, with and without a doorway to an extension. Each wall has
# three construction variants. The exterior wall is its interior's XESP.
SIDES = {
    **dict.fromkeys((0x0300314A, 0x0300314B, 0x03003151, 0x03003152), LEFT),
    **dict.fromkeys((0x0300314E, 0x0300314F, 0x03003155, 0x03003156), RIGHT),
}


def active(buildings, rows, selected):
    """Retain one completed roof per required unit when baking sky and shelter.

    Mutually exclusive wings occupy the same space. Baking all possible roofs
    together would permanently shade exposed hall panes. A side extension
    that closes a sightline instead blocks the corresponding view at runtime.
    """
    world = buildings.world
    house = rows[0]
    fit = house if 'exteriorRef' in house else buildings.fits[tuple(house[k] for k in KEY)]
    shell = world.refs[int(fit['exteriorRef'], 16)]
    refs = buildings.placed[shell.world]
    required = {shell.base} if shell.base == SMALL else {HALL, VESTIBULE, shell.base}
    # Select the actual shell first. Other repeated copies of a given roof
    # have the same geometry but belong to a different construction stage.
    retained = {shell.base: shell.fid}
    for i in np.flatnonzero(selected):
        ref = refs[i]
        if ref.base >> 24 != 3 or np.linalg.norm(ref.xyz-shell.xyz) > 2:
            continue
        selected[i] = ref.base in required and retained.setdefault(ref.base, ref.fid) == ref.fid


def _lights(buildings, ref):
    parts = buildings.glass(buildings.world.meshes[ref.base])
    return [p for p in placed(parts, ref) if p.texture == 'wrwindows01.dds'
            and 23.7 < p.w < 24.2 and 121 < p.h < 123 and 'tilted' not in p.issues]


def paired_lights(inside, outside, origin, turn):
    """Project in kit space. On double-faced walls use the recessed side only."""
    claimed = set()
    for pane in inside:
        normal = -turn @ pane.normal
        expected = origin + turn @ pane.center
        candidates = []
        for i, face in enumerate(outside):
            if face.normal @ normal < .999:
                continue
            delta = face.center - expected
            depth = delta @ normal
            if 9 < depth < 12 and np.linalg.norm(delta-normal*depth) < .4:
                candidates.append((i, face))
        if not candidates:
            continue
        if len(candidates) != 1 or candidates[0][0] in claimed:
            raise ValueError('Ambiguous Hearthfire glass')
        index, face = candidates[0]
        claimed.add(index)
        yield pane, face


def _row(editor, door, shell, pane, face, blockers):
    owner = pane.ref
    # The glass has a pointed head and foot. Straight shoulders run from
    # -41.6 to +42.4 with a narrower inner border at 9.6 units on each side.
    width, height = '18.0', '76.0'
    xyz = pane.center + pane.normal*1.15
    ids = (owner.cell, door.fid, door.link, owner.fid, owner.base, shell.fid)
    row = {k: f'{v:08X}' for k, v in zip(('cell','door','linked','ref','base','exteriorRef'), ids)}
    pose = (*xyz, *-pane.normal[:2], *face.center, *face.normal[:2])
    row.update((k, f'{v:.7f}') for k,v in zip('x y z nx ny X Y Z NX NY'.split(), pose))
    # A second outer layer on the completed hall projects 0.8 units past
    # the individual wall. Keep the overlay in front of both layers.
    row.update(editor=editor, material='diamond', status='candidate', scale='1',
               w=width, h=height, exteriorW=width, exteriorH=height, exteriorDZ='0',
               exteriorBias='1.70' if owner.base in SIDES else '0.90',
               blockers=','.join(f'{fid:08X}' for fid in sorted(blockers)) or '-')
    return row


def matches(buildings):
    world = buildings.world
    rooms = defaultdict(list)
    shells = defaultdict(list)
    for ref in world.refs.values():
        if ref.cell in HOMES and not ref.world:
            rooms[ref.cell].append(ref)
        if ref.world and ref.base in (SMALL, VESTIBULE):
            shells[ref.base].append(ref)
    for cell in HOMES:
        if cell not in rooms:
            continue
        refs = rooms[cell]
        # Wing trapdoors and upper balconies are optional. The front
        # entrance remains at the same spot after remodeling the small house.
        door, = (r for r in refs if r.base == FRONT and r.link and
                 np.linalg.norm(r.xyz-[0, -1536, 0]) < 1)
        link = world.refs[door.link]
        if not link.world or link.link != door.fid:
            raise ValueError(f'Broken Hearthfire entrance {door.fid:08X}')
        entry = {}
        for base, kit in ((STARTER, SMALL), (ENTRY, VESTIBULE)):
            entry[base], = (r for r in shells[kit] if r.world == link.world and
                            np.linalg.norm(link.xyz-r.xyz-rotation(*r.angles) @ door.xyz) < 8)
        original, = (r for r in refs if r.base == STARTER)
        origin = entry[STARTER].xyz
        turn = rotation(*entry[STARTER].angles)
        wings = defaultdict(list)
        decks = defaultdict(list)
        for r in refs:
            if r.base in WINGS:
                wings[WINGS[r.base]].append(r.enable_parent)
            if r.base in DECKS and not r.inverted:
                decks[DECKS[r.base]].append(r.enable_parent)
        for ref in sorted(refs, key=lambda r: r.fid):
            if ref.base in entry:
                shell = entry[ref.base]
                if ref.base == ENTRY and not (ref.inverted and shell.inverted and
                        ref.enable_parent == shell.enable_parent == original.fid):
                    raise ValueError('Hearthfire entry hall no longer follows the starter house')
            elif ref.base in SIDES or ref.base in WINGS:
                shell = world.refs[ref.enable_parent]
                if ref.inverted or shell.base != WINGS.get(ref.base, ref.base):
                    raise ValueError(f'Unexpected Hearthfire wall variant {ref.fid:08X}')
            else:
                continue
            if shell.world != link.world or np.linalg.norm(shell.xyz-origin) > 1:
                raise ValueError(f'Hearthfire wall belongs to another lot {shell.fid:08X}')
            blockers = list(wings[SIDES[ref.base]]) if ref.base in SIDES else []
            if ref.base in LOWER:
                blockers.extend(decks[SIDES[ref.base]])
            inside = _lights(buildings, ref)
            if ref.base in SIDES:
                inside = [p for p in inside if p.normal @ (ref.xyz-p.center) > 0]
            outside = _lights(buildings, shell)
            pairs = list(paired_lights(inside, outside, origin, turn))
            if len(pairs) != 4:
                raise ValueError(f'Expected four Hearthfire panes on {ref.fid:08X}, got {len(pairs)}')
            for pane, face in pairs:
                yield _row(world.cells[cell], door, shell, pane, face, blockers)
