"""Skaal Village, Thirsk and the Abandoned Lodge. Fit the accessible glass on the Solstheim shells."""
from collections import defaultdict
from functools import lru_cache

import numpy as np

from CityWindows import ROOT_TURNS, profile
from FindWindows import bearing, placed, rotation

# Interior CELL -> exterior building REFR and preferred entrance REFR.
# Baldor's house bends at the center, and the two end doors face different ways.
# The Great Hall has a second entrance behind its end bay.
HOUSES = {
    0x04018F45: (0x04019840, 0x04018F90),  # Deor
    0x04018F46: (0x04019C72, 0x04018F85),  # Morwen
    0x04018F47: (0x0401983F, 0x04018F7A),  # Oslaf
    0x04018F48: (0x04019C70, 0x04018F6F),  # Wulf
    0x04018F49: (0x0401982B, 0x0401AA70),  # Baldor
    0x04018F4A: (0x04019C71, 0x04018F59),  # Edla
    0x04018F4B: (0x04019820, 0x0402B249),  # Great Hall
    0x04017A00: (0x04019841, 0x04017A01),  # Shaman
    0x04016FEB: (0x04026AC7, 0x04016FFA),  # Thirsk
    0x0401DA5D: (0x04017B67, 0x0401DA8A),  # Abandoned Lodge
}
UP = np.array([0., 0., 1.])


def openings(pane, street):
    """Yield the part of each pane inside the painted frame, from sill to arch."""
    w, h = pane.w, pane.h
    if pane.texture == 'farmwindowinterior01.dds' and 39 < w < 55 and 45 < h < 47:
        yield 'sash', w, h, 0.
    elif pane.texture == 'dlc2thirskwindow01.dds':
        if street and 40 < w < 42 and 132 < h < 135:
            yield 'thirsk', w-4, 108., -4.
        if not street and 53 < w < 57 and 179 < h < 181:
            yield 'thirsk', w-5, 146., -5.
    elif pane.texture == 'wrwindows01.dds':
        if not street and 39 < w < 41 and 366 < h < 368:
            # Each tall Great Hall opening has two separate panes outside.
            # Keep both cameras on one vertical scale and preserve the rail.
            yield 'lower', w-4, 170., -93.
            yield 'upper', w-4, 176., 90.
        elif street and 52 < w < 55 and 103 < h < 111:
            yield ('upper' if h > 108 else 'lower'), w-4, h-4, 0.
        elif street and 40 < w < 42 and 78 < h < 80:
            yield 'arch', w-6, 59., 4.
        elif shape := profile(w, h, street):
            yield shape


def assign(choices):
    """Maximize valid matches, then minimize total error on a single wall."""
    @lru_cache(maxsize=None)
    def fit(i, used):
        if i == len(choices):
            return 0, 0., ()
        best = fit(i+1, used)
        for j, score in choices[i]:
            if used & (1 << j):
                continue
            count, cost, tail = fit(i+1, used | (1 << j))
            best = min(best, (count-1, cost+score, ((i, j),)+tail))
        return best
    return fit(0, 0)[2]


def room_glass(buildings, refs):
    seen = set()
    # Two identical Great Hall walls share a position. Prefer 02C7C5,
    # which survives both the vanilla game and USSEP disabling 02C783.
    for ref in sorted(refs, key=lambda r: (r.fid == 0x0402C783, r.fid)):
        name = buildings.world.meshes[ref.base]
        if not any(tag in name for tag in ('win', 'thirskmeadhallinterior', 'farmint2end')):
            continue
        undo = rotation(0, 0, ROOT_TURNS.get(ref.base, 0)*np.pi/2)
        for pane in placed(buildings.glass(name), ref):
            normal = -(undo @ pane.normal)
            center = ref.xyz + undo @ (pane.center-ref.xyz) - normal*1.15
            for kind, w, h, dz in openings(pane, False):
                point = center + UP*dz
                # The Great Hall has two overlapping kit pieces at one bay.
                key = tuple(point.round(1))
                if key not in seen:
                    seen.add(key)
                    yield kind, ref, point, normal, w, h


def row(world, door, link, shell, indoor, outdoor, scale):
    kind, ref, point, n, w, h = indoor
    pane, width, height, offset = outdoor
    # Edla's west glass tilts by nearly three units at the upper edge.
    bias = 3.25 if kind == 'arch' and pane.h < 80 else 1.3
    fields = 'x y z nx ny w h X Y Z NX NY scale exteriorW exteriorH exteriorDZ exteriorBias'.split()
    vals = (*point, *n[:2], w, h, *pane.center, *pane.normal[:2], scale, width, height, offset, bias)
    result = {k: f'{value:.7f}' for k, value in zip(fields, vals, strict=True)}
    ids = (ref.cell, door.fid, link.fid, ref.fid, ref.base, shell.fid)
    result.update((k, f'{v:08X}') for k, v in zip('cell door linked ref base exteriorRef'.split(), ids))
    style = 'clear' if kind in ('lower', 'upper') else 'diamond'
    if kind == 'sash':
        style = 'sash'
    result.update(status='candidate', material=style, editor=world.cells[ref.cell])
    return result


def at_baldors_bend(buildings, door, link, shell, indoor):
    """The side arch bends across a pair of sharply canted triangular lights.

    Their footprint supplies a measured room-side view. Leave the split
    triangles in place outside so glass never bridges the angled timbers.
    """
    world = buildings.world
    turn = rotation(0, 0, bearing(door, link)[0])
    aim = turn @ indoor[3]
    panels = [p for p in placed(buildings.glass(world.meshes[shell.base]), shell)
              if 19 < p.w < 22 and 78 < p.h < 80 and p.normal @ aim > .995]
    if len(panels) < 2:
        return
    t = np.array([-aim[1], aim[0], 0.])
    panels.sort(key=lambda p: p.center @ t)
    ends = panels[0], panels[-1]
    span = (ends[1].center-ends[0].center) @ t
    if not 19 < span < 22:
        return
    center = (ends[0].center+ends[1].center)*.5 + aim*3.5
    result = row(world, door, link, shell, indoor, (ends[0], 36., 60., 0.), .67)
    result.update(status='outward')
    result.update((k, f'{v:.7f}') for k, v in zip(('X','Y','Z','NX','NY'), (*center, *aim[:2])))
    yield result


def matches(buildings):
    world = buildings.world
    rooms = defaultdict(list)
    for ref in world.refs.values():
        if ref.cell in HOUSES and not ref.world and ref.base in world.meshes:
            rooms[ref.cell].append(ref)
    for cell, (fid, entrance) in HOUSES.items():
        if cell not in rooms:
            continue
        shell = world.refs[fid]
        door = world.refs[entrance]
        link = world.refs[door.link]
        angle, issues = bearing(door, link)
        if issues or door.cell != cell or link.link != door.fid or shell.world != link.world or not shell.world:
            raise ValueError(f'Invalid Solstheim door pair at {cell:08X}')
        turn = rotation(0, 0, angle)
        outside, inside = defaultdict(list), defaultdict(list)
        for p in placed(buildings.glass(world.meshes[shell.base]), shell):
            for key, w, h, dz in openings(p, True):
                outside[key].append((p, w, h, dz))
        for item in room_glass(buildings, rooms[cell]):
            inside[item[0]].append(item)
        for kind, panes in inside.items():
            street = outside[kind]
            scale = .75 if kind in ('lower', 'upper', 'thirsk') else .67
            if kind == 'sash':
                scale = 1.
            choices = []
            for _, ref, point, normal, w, h in panes:
                predicted = link.xyz + turn @ (point-door.xyz)*scale
                # The Lodge door is offset on the upper floor. The two
                # gables use their original pane spacing at both ends.
                if kind == 'sash':
                    predicted += turn @ [262.5 if normal[0] < 0 else 250.5, -14.9, 0.]
                # Thirsk's exterior is three quarters as long but only
                # half as wide at the hearth. A single door-based scale
                # shifts the curved end panes onto their neighbors.
                if kind == 'thirsk':
                    predicted += turn @ [-.25*(point-door.xyz)[0], 0., 0.]
                direction = turn @ normal
                options = []
                for i, (p, _, _, _) in enumerate(street):
                    facing = direction @ p.normal
                    distance = np.linalg.norm(p.center-predicted)
                    # The outer Thirsk wall curves around the hearth. The two
                    # halves at Baldor's turn through thirty degrees.
                    threshold = .72 if kind == 'thirsk' else .84 if cell == 0x04018F49 else .97
                    if facing > threshold and distance < (320 if cell == 0x04018F49 else 190):
                        options.append((i, distance + 100*(1-facing)))
                choices.append(options)
            selected = dict(assign(choices))
            for i, pane in enumerate(panes):
                if i in selected:
                    yield row(world, door, link, shell, pane, street[selected[i]], scale)
                elif cell == 0x04018F49 and kind == 'arch' and pane[3][0] > .99:
                    yield from at_baldors_bend(buildings, door, link, shell, pane)
