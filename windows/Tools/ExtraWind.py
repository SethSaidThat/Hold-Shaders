# SPDX-License-Identifier: GPL-3.0-or-later
"""Survey the uncovered rear timber lights and the palace storeroom slit.

Supply the game Data directory, the previous four maps and a fresh output
directory. These openings have no street-side glass in the exterior meshes.
"""
import argparse
import csv
import tempfile
from pathlib import Path

import numpy as np
import WindowShelter as shelter
import WindowSun as sun
from RemeasureHoldWindows import (KEY, TABLES, fid, key, placement, require,
                                  runtime_key, validate_apertures, values)

# Room ref, mesh, template ref, outdoor shell, scale, full interior dimensions,
# outward normal, pairs of room and outdoor centres. The rear of the shop
# is behind a return wall. Measure shelter and sun below its own eave.
# The west slit in the store room has no matching exterior light. Its
# projected camera faces the finished west return, clear of the gap below
# the north edge of the palace. The indoor frame and crate remain in place.
BANKS = (
    (0x7BB25, 0x79040, 0x7BB69, 0x4B715, .85, 26.30, 45.60, (0., -1., 0.), (
        ((-1003.237, -3523.008, 435.031), (136529.034, 34676.0, -11935.334)),
        (( -962.100, -3523.008, 435.129), (136564.000, 34676.0, -11935.251)),
        (( -922.748, -3523.003, 435.105), (136597.450, 34676.0, -11935.271)),
    )),
    (0x7BB19, 0x7903A, 0x7BB69, 0x4B715, .85, 26.30, 45.60, (0., -1., 0.), (
        ((-1643.237, -3331.816, 179.031), (136435.034, 34708.4, -12115.584)),
        ((-1602.100, -3331.816, 179.129), (136470.000, 34708.4, -12115.501)),
        ((-1562.748, -3331.811, 179.105), (136503.450, 34708.4, -12115.521)),
    )),
    (0xC0F33, 0x93EF5, 0xC0F35, 0x58ABF, 1., 24.85, 98.1, (-1., 0., 0.), (
        ((-4258.80166, -1984.00562, 163.01721), (132960., 43408., -11392.)),
    )),
)


def generate(data, source, output, banks=BANKS):
    require(source.resolve() != output.resolve(), 'Use separate map directories')
    tables = {}
    for name in TABLES:
        with (source / (name + '.tsv')).open(encoding='utf-8-sig', newline='') as stream:
            tables[name] = list(csv.DictReader(stream, delimiter='\t'))
    rooms = tables['Windows']
    sites, groups, new = {}, {}, []
    with tempfile.TemporaryDirectory() as scratch, np.errstate(invalid='ignore', divide='ignore'):
        buildings = shelter.Buildings(data, Path(scratch))
        buildings.archive.roots.clear()
        world = buildings.world
        for ref, base, template, shell, scale, w, h, direction, openings in banks:
            previous = next(r for r in rooms if r['ref'] == fid(template))
            real, owner = world.refs[ref], world.refs[shell]
            door = world.refs[int(previous['door'], 16)]
            link = world.refs[door.link]
            require(real.base == base and real.cell == door.cell and previous['cell'] == fid(real.cell)
                    and link.link == door.fid and previous['linked'] == fid(link.fid)
                    and link.world == owner.world and not any(f.modded or f.initially_disabled
                        for f in (real, owner, door, link)), f'Changed references at {fid(ref)}')
            for inside, outside in openings:
                row = dict(previous, ref=fid(ref), base=fid(base), status='outward', material='clear')
                row.update(values('x y z nx ny w h', (*inside, *direction[:2], w, h)))
                row.update(values('X Y Z NX NY scale', (*outside, *direction[:2], scale)))
                row.update(placement('ref', real))
                require(all(key(r) != key(row) for r in rooms), f'Duplicate opening {fid(ref)}')
                new.append(row)
                sites[key(row)] = (np.array(outside), np.array(direction), w*scale, h*scale, fid(shell))
                groups.setdefault(shell, []).append(row)
        validate_apertures(rooms, new, False)
        buildings.fits = {k: {'exteriorRef': v[-1]} for k, v in sites.items()}
        buildings.aperture = lambda r: sites[key(r)]
        for shell, bank in groups.items():
            roof = buildings.nearby(bank)
            lo, hi = roof.min(axis=1), roof.max(axis=1)
            scene, meshes, origin = sun.geometry(buildings, bank)
            for row in bank:
                site = sites[key(row)]
                point, normal, width, height, _ = site
                tangent = np.array([-normal[1], normal[0], 0.])
                samples = [point - origin + tangent*x*width + [0., 0., z*height]
                           for x in (-.4, 0., .4) for z in (-.4, 0., .4)]
                hits = scene.run(np.asarray(samples, dtype=np.float32),
                                 np.tile(normal, (len(samples), 1)).astype(np.float32), query='DISTANCE')
                require(float(hits.min()) > 64., f"Blocked facade at {row['ref']}")
                weather = shelter.measure(roof, lo, hi, site)
                lighting = sun.visibility(scene, origin, site, row['material'])
                require(weather[-1] == fid(shell) and len(lighting) == len(sun.SKY), 'Invalid weather data')
                fields = {k: row[k] for k in KEY}
                tables['Shelter'].append(dict(fields, **dict(zip(shelter.HEADER[5:], weather, strict=True))))
                tables['Sun'].append(dict(fields, visibility=lighting))
            del scene, meshes
        require(not buildings.missing, f'Missing meshes {buildings.missing}')
    # The south-facing rear shell overlooks an unfinished part of Windhelm.
    # Keep weather at the eave, then rotate only the outward cameras east.
    # These two banks flank the measured 7BB1C arch on the populated street.
    # Preserve each pane's signed tangent offset and exact elevation.
    frontage = {fid(0x7BB25): (136564., 137126., 34910.),
                fid(0x7BB19): (136470., 137078., 35148.)}
    for row in new:
        if row['ref'] in frontage:
            rear, east, north = frontage[row['ref']]
            offset = float(row['X']) - rear
            row.update(values('X Y NX NY', (east, north + offset, 1., 0.)))
    rooms.extend(new)
    ids = set(map(runtime_key, rooms))
    require(len(ids) == len(rooms) and set(map(runtime_key, tables['Exterior'])) <= ids and
            all(len(tables[t]) == len(ids) and set(map(runtime_key, tables[t])) == ids
                for t in ('Shelter', 'Sun')), 'Inconsistent window keys')
    output.mkdir(parents=True, exist_ok=True)
    for name, rows in tables.items():
        with (output / (name + '.tsv')).open('w', encoding='utf-8', newline='') as stream:
            writer = csv.DictWriter(stream, rows[0].keys(), delimiter='\t', lineterminator='\n')
            writer.writeheader()
            writer.writerows(rows)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ('data', 'source', 'output'):
        parser.add_argument(arg, type=Path)
    args = parser.parse_args()
    generate(args.data, args.source, args.output)
