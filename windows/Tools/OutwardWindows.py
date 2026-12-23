"""Inside-only views for real windows with no second opening on the street.

Separate room and street models can have different window counts. Keep the
original facade intact. Resolve the view through the linked entrance, measuring
the wall on that building only, never a loose match on the opposite street.
"""
from collections import defaultdict
from functools import lru_cache

import numpy as np

import CapitalWindows as capitals
import CityWindows as city
import RuralWindows as rural
from BuildWindows import behind_inn_roof, material
from FindWindows import bearing, placed, rotation
from WindowExterior import UP, tangent, street_access
from WindowShelter import FACADES, SHOPS

# Match the scale of a complete wall, including the spaces between bays.
# The Solitude smithy, rear wall at Heartwood and the castle galleries have
# no single street light to establish this from the size of the glass.
WALL_SCALES = {0x37EE0: .60, 0x161FE: .67, 0x165A3: .70, 0x80C6A: .67, 0x1677C: 1.}
# Yaw on these two entrances was checked against the building itself. Their
# teleport landing points are off to one side of the door.
CHECKED_YAWS = {0x37F45, 0x1A704}


def rect(row):
    tex = row['texture']
    w, h = (float(row[k]) for k in 'wh')
    if any(f in row['flags'].split(',') for f in
           ('sliver', 'plugin_review', 'tilted', 'short_landing', 'one_way')):
        return
    if tex in rural.TEXTURES:
        style = material(dict(row, status='candidate', flags='ok', residual='0', scale='1'))
        if style:
            inset = 5 if style == 'clear' else 0
            return style, w-inset, h-inset, 0.
    elif tex == 'wrwindows01.dds':
        shape = city.profile(w, h, False)
        if shape:
            return ('diamond', *shape[1:])
        if 47 < w < 55 and 232 < h < 235:
            return 'diamond', w-3, 211., -1.
    elif tex != 'hhwin01.dds':
        shape = capitals.opening(tex, w, h, 'irregular' in row['flags'])
        if shape:
            return ('clear', *shape[1:])


def wall_position(triangles, predicted, n, limit):
    """First substantial vertical surface when approaching from outdoors.

    Cast a small bundle in the horizontal plane. Require a majority of hits
    on one plane. This avoids placing a camera on a beam or the ridge above
    an attic. Compute intersections relative to the predicted coordinates.
    """
    t = tangent(n)
    geom = (triangles-predicted) @ np.stack((n, t, UP)).T
    lo, hi = geom.min(axis=1), geom.max(axis=1)
    close = np.all((lo < [limit, 18., 24.]) & (hi > [-limit, -18., -24.]), axis=1)
    a, b, c = geom[close].transpose(1, 0, 2)
    normal = np.cross(b-a, c-a)
    keep = (abs(normal[:, 0]) > .94*np.linalg.norm(normal, axis=1)) & (abs(normal[:, 0]) > .1)
    a, b, c, normal = (v[keep] for v in (a, b, c, normal))
    if not len(a):
        return
    u, v = b-a, c-a
    hits = []
    for side in (-16, 0, 16):
        for z in (-20, 0, 20):
            y0, z0 = side-a[:, 1], z-a[:, 2]
            left = (y0*v[:, 2]-z0*v[:, 1])/normal[:, 0]
            right = (z0*u[:, 1]-y0*u[:, 2])/normal[:, 0]
            inside = (left >= -.00001) & (right >= -.00001) & (left+right <= 1.00001)
            if inside.any():
                hits.append((a[:, 0]+left*u[:, 0]+right*v[:, 0])[inside].max())
    if len(hits) >= 5:
        depth = float(np.median(hits))
        if abs(depth) <= limit and np.count_nonzero(abs(np.array(hits)-depth) < 12) >= 5:
            return predicted + n*(depth+2.)


def view(faces, structure, lo, hi, predicted, direction, width, height, limit):
    # Reject remote triangles before transforming the whole building for
    # every window in a long gallery.
    span = abs(direction)*(limit+110) + abs(tangent(direction))*(width*.5+130)
    span[2] = height*.5+115
    structure = structure[np.all((hi >= predicted-span) & (lo <= predicted+span), axis=1)]
    anchor = wall_position(structure, predicted, direction, limit)
    # Street glass can be recessed into a hole in the shell. Use its plane
    # to bridge small gaps, without snapping adjacent panes to one center.
    choices = []
    for q in faces:
        if q.normal @ direction < .97 or q.w < 16 or q.h < 24:
            continue
        d = q.center-predicted
        side, depth = abs(d @ tangent(direction)), d @ direction
        if abs(depth) > limit or side > max(q.w, 85) or abs(d[2]) > max(q.h*.55, 90):
            continue
        choices.append((abs(depth)+side+abs(d[2]), depth))
    if anchor is None and choices:
        anchor = predicted + direction*(min(choices)[1]+2)
    if anchor is None:
        # A row of windows can coincide with a gap in the facade. Recover
        # the depth from matching wall sections on both sides of that gap.
        for axis in (tangent(direction)*min(80., width*.5+28), UP*min(85., height*.5+24)):
            left = wall_position(structure, predicted-axis, direction, limit)
            right = wall_position(structure, predicted+axis, direction, limit)
            if left is not None and right is not None and abs((right-left) @ direction) < 18:
                anchor = (left+right)*.5
                break
    if anchor is not None and street_access(structure, anchor, direction, width, height, .9) != 'blocked':
        return anchor


def matches(buildings, discovery, pairs):
    world = buildings.world
    shells, occupied = defaultdict(set), defaultdict(list)
    for module in (city, capitals, rural):
        for attr in ('SHELLS', 'EXTRA_SHELLS'):
            for cell, fid in getattr(module, attr, {}).items():
                shells[cell].add(fid)
    # Doors, gallery and tower are separate exterior pieces of Dragonsreach.
    shells[0x165A3].add(0x56ABF)
    shells[0x80C6A].add(0x8FC42)
    for r in pairs:
        cell = int(r['cell'], 16)
        shells[cell].add(int(r['exteriorRef'], 16))
        occupied[cell].append(np.array([float(r[k]) for k in 'xyz']))

    @lru_cache(maxsize=4)
    def geometry(fid):
        shell = world.refs[fid]
        name = world.meshes[shell.base]
        faces = list(placed(buildings.glass(name), shell))
        local, _ = buildings.local(name)
        triangles = local @ rotation(*shell.angles).T*shell.scale + shell.xyz
        return faces, triangles, triangles.min(axis=1), triangles.max(axis=1)

    for row in discovery:
        cell = int(row['cell'], 16)
        if not shells[cell] or cell in FACADES or cell in SHOPS:
            continue
        # Do not reopen rejected windows facing straight into the inn roof.
        if behind_inn_roof(row):
            continue
        spec = rect(row)
        if not spec:
            continue
        style, w, h, dz = spec
        ref, door, link = (world.refs[int(row[k], 16)] for k in ('ref', 'door', 'linked'))
        if ref.cell != cell or door.cell != cell or door.link != link.fid or link.link != door.fid:
            continue
        # The college has two exits. Choosing an entrance separately for
        # each light in a single frame can send its halves to different
        # sides of the building. Keep the shared frame on the lower exit.
        if cell == 0x16A0C and ref.fid == 0x6C904:
            door, link = world.refs[0x16AAA], world.refs[0x37F41]
            if door.cell != cell or door.link != link.fid or link.link != door.fid:
                continue
            row = dict(row, door=f'{door.fid:08X}', linked=f'{link.fid:08X}')
        point, normal = city.interior(row, ref)
        inside = point-normal*1.15+UP*dz
        if any(np.linalg.norm(q-inside) < 5 for q in occupied[cell]):
            continue
        yaw, issues = bearing(door, link)
        if issues and link.fid not in CHECKED_YAWS:
            continue
        if abs(inside[2]-door.xyz[2]-50) < 55 and np.linalg.norm((inside-door.xyz)[:2]) < 24:
            # A projected window must leave the door opening clear.
            continue
        turn = rotation(0, 0, yaw)
        direction = turn @ normal
        scale = float(row['scale'])
        if style == 'diamond':
            scale = .75 if 179 < float(row['h']) < 181 else .67
        scale = WALL_SCALES.get(cell, scale)
        predicted = link.xyz + turn @ (inside-door.xyz)*scale
        if cell in capitals.TOWER:
            predicted[2] = capitals.TOWER[cell]
        options = []
        for fid in sorted(shells[cell]):
            shell = world.refs[fid]
            if not shell.world or shell.world != link.world or shell.modded:
                continue
            outside = view(*geometry(fid), predicted, direction, w*scale, h*scale,
                           215 if row['texture'] in rural.TEXTURES else 460)
            if outside is not None:
                options.append((np.linalg.norm(outside-predicted), fid, outside))
        if not options:
            continue
        distance, fid, outside = min(options, key=lambda item: item[:2])
        occupied[cell].append(inside)
        result = dict(row, material=style, status='outward', exteriorRef=f'{fid:08X}',
                      residual=f'{distance:.2f}', scale=f'{scale:.7f}', flags='outward')
        values = (*inside, *normal[:2], w, h, *outside, *direction[:2])
        result.update((k, f'{v:.7f}') for k, v in zip('x y z nx ny w h X Y Z NX NY'.split(), values))
        if ref.base != 0x6ABB2:
            yield result
            continue

        # Solitude's double lancet has four columns and four courses of
        # rectangular glass below a painted crown. Leave the original
        # leading between the lights. Each shares the same wall projection.
        pitch = float(row['w']) * .956 / 4
        rise = float(row['h']) * .628 / 4
        sill_center = point - normal*1.15 - UP*(float(row['h'])*.17)
        for y in range(4):
            for x in range(4):
                dx, dz = (x-1.5)*pitch, (y-1.5)*rise
                pane = sill_center + tangent(normal)*dx + UP*dz
                target = outside + (tangent(direction)*dx + UP*(pane[2]-inside[2]))*scale
                light = result.copy()
                fields = 'x y z w h X Y Z'.split()
                vals = (*pane, pitch-1.12, rise-1.22, *target)
                light.update((k, f'{v:.7f}') for k, v in zip(fields, vals, strict=True))
                yield light


def pair_street(buildings, views, pairs):
    """Revisit unused street glass after measuring the room's wall plane.

    A doorway prediction can miss an entire offset wing. The measured plane
    gives a second, much tighter test. A light can have only one room and
    the new rectangle must itself pass the shell visibility check.
    """
    world = buildings.world
    used = defaultdict(list)
    groups = defaultdict(list)
    for r in pairs:
        used[int(r['exteriorRef'], 16)].append(rural.point(r))
    for r in views:
        if int(r['base'], 16) == 0x6ABB2:
            continue  # The street shell has no matching subdivided frame.
        if r['material'] == 'clear' and r['texture'] not in rural.TEXTURES:
            groups[int(r['exteriorRef'], 16)].append(r)
    for fid, rows in groups.items():
        shell = world.refs[fid]
        name = world.meshes[shell.base]
        faces = []
        for q in placed(buildings.glass(name), shell):
            if 'tilted' in q.issues or q.texture == 'hhwin01.dds':
                continue
            shape = capitals.opening(q.texture, q.w, q.h, 'irregular' in q.issues)
            if shape and not any(np.linalg.norm(q.center-p) < 3. for p in used[fid]):
                faces.append((q, shape))
        options = []
        for i, r in enumerate(rows):
            point = rural.point(r)
            normal = np.array([float(r['NX']), float(r['NY']), 0.])
            w, h = float(r['w']), float(r['h'])
            for q, (_, width, height, offset) in faces:
                if q.normal @ normal < .985 or not .65 < (w/h)/(width/height) < 1.55:
                    continue
                delta = q.center+UP*offset-point
                side, depth = abs(delta @ tangent(normal)), abs(delta @ normal)
                if side > max(58., width) or depth > 84. or abs(delta[2]) > max(72., height*.8):
                    continue
                options.append((np.linalg.norm(delta), i, q, width, height, offset))
        if not options:
            continue
        local = buildings.local(name)[0]
        structure = local @ rotation(*shell.angles).T*shell.scale + shell.xyz
        for score, i, q, width, height, offset in sorted(options, key=lambda x: x[0]):
            r = rows[i]
            if r['status'] != 'outward' or any(np.linalg.norm(q.center-p) < 3. for p in used[fid]):
                continue
            if street_access(structure, q.center+UP*offset, q.normal, width, height, .90) == 'blocked':
                continue
            used[fid].append(q.center)
            r.update(status='candidate', flags='wall_match', residual=f'{score:.2f}')
            fields = 'X Y Z NX NY exteriorW exteriorH exteriorDZ'.split()
            vals = (*q.center, *q.normal[:2], width, height, offset)
            r.update((k, f'{v:.7f}') for k, v in zip(fields, vals, strict=True))
