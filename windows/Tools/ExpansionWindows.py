"""Measure original expansion glass using the local masters and mesh archives."""
import argparse
from collections import Counter, defaultdict
import csv
import gc
import math
from pathlib import Path
import sys
import tempfile

import BuildWindows as live
import DawnguardWindows
import HearthWindows
import SolstheimWindows
import WindowExterior as street
import WindowShelter as weather
import WindowSun as sun

GUARDS = weather.KEY + ['owner'] + [f'block{i}' for i in range(1,7)]
MODULES = ((2, 'Dawnguard', DawnguardWindows), (3, 'Hearthfire', HearthWindows),
           (4, 'Dragonborn', SolstheimWindows))
NAMES = {
    'DLC1VampireCastleDungeon02': 'Castle Volkihar ruins',
    'DLC1VampireCastleGuildhall': 'Castle Volkihar guild hall',
    'BYOHHouse1Falkreath': 'Lakeview Manor',
    'BYOHHouse2Hjaalmarch': 'Windstad Manor',
    'BYOHHouse3Pale': 'Heljarchen Hall',
    'DLC2AbandonedLodge': 'Abandoned Lodge',
    'DLC2SVBaldorIronShapersHouse': "Baldor Iron-Shaper's House",
    'DLC2SVDeorsHouse': "Deor's House",
    'DLC2SVEdlasHouse': "Edla's House",
    'DLC2SVGreathall': 'Skaal Village Great Hall',
    'DLC2SVMorwensHouse': "Morwen's House",
    'DLC2SVOslafsHouse': "Oslaf's House",
    'DLC2SVShamansHutInterior': "Shaman's Hut",
    'DLC2SVWulfWildbloodsHouse': "Wulf Wild-Blood's House",
    'DLC2ThirskMeadHallInterior01': 'Thirsk Mead Hall',
}


def key(row):
    return tuple(row[k] for k in weather.KEY)


def guard_fields(row):
    owner = row.get('guard') or row['exteriorRef']
    blocked = row.get('blockers', '-')
    blockers = blocked.split(',') if blocked and blocked != '-' else []
    if len(blockers) > 6 or len(set([owner]+blockers)) != 1+len(blockers):
        raise ValueError(f"Invalid construction stages at {key(row)}")
    if any(int(x,16) >> 24 != 3 for x in [owner]+blockers):
        raise ValueError(f"Expected Hearthfire construction references at {key(row)}")
    return [*key(row), owner, *blockers, *(['00000000']*(6-len(blockers)))]


def measurements(buildings):
    world = buildings.world
    found = set()
    for master, name, module in MODULES:
        rows = list(module.matches(buildings))
        print(name, len(rows), 'sections in', len({r['cell'] for r in rows}), 'interiors', flush=True)
        if not rows:
            raise ValueError(f'No measured glass for {name}')
        for row in sorted(rows, key=key):
            cell = int(row['cell'], 16)
            door, link, ref, shell = (world.refs[int(row[k], 16)] for k in
                                      ('door','linked','ref','exteriorRef'))
            if (cell >> 24 != master or ref.cell != cell or ref.world or ref.base != int(row['base'],16)
                    or door.cell != cell or door.link != link.fid or link.link != door.fid
                    or not link.world or link.world != shell.world or world.cells[cell] != row['editor']):
                raise ValueError(f"Incorrect entrance or facade for {key(row)}")
            if (key(row) in found or row['status'] not in ('candidate','outward')
                    or row['material'] not in ('sash','diamond','clear')
                    or not all(math.isfinite(float(row[k])) for k in live.COLUMNS[5:-1])
                    or not all(2 < float(row[k]) < 1024 for k in 'wh')
                    or not .2 < float(row['scale']) < 4.
                    or not all(abs(math.hypot(float(row[x]),float(row[y]))-1) < .00002
                               for x,y in (('nx','ny'), ('NX','NY')))):
                raise ValueError(f"Invalid or duplicate opening at {key(row)}")
            if master == 3:
                for fid in guard_fields(row)[5:]:
                    if int(fid,16) and world.refs[int(fid,16)].world != shell.world:
                        raise ValueError('Guard belongs to another world')
            found.add(key(row))
            pose = (*ref.xyz, *ref.angles, ref.scale)
            row.update(('ref_'+k, f'{v:.9f}') for k,v in zip(live.PLACEMENT, pose, strict=True))
            yield row


def exposure(buildings, rows):
    groups = defaultdict(list)
    buildings.fits = {key(r): r for r in rows}
    for r in rows:
        # Do not let mutually exclusive house layouts shadow each other.
        shell = buildings.world.refs[int(r['exteriorRef'],16)]
        variant = shell.base if r['cell'].startswith('03') else 0
        groups[r['cell'],r['linked'],variant].append(r)
    roof, sky = {}, {}
    for i, group in enumerate(groups.values(), 1):
        triangles = buildings.nearby(group)
        lo,hi = triangles.min(axis=1),triangles.max(axis=1)
        scene, meshes, origin = sun.geometry(buildings,group)
        for row in group:
            p = buildings.aperture(row)
            roof[key(row)] = weather.measure(triangles, lo, hi, p)
            sky[key(row)] = sun.visibility(scene, origin, p, row['material'])
        del meshes, scene
        gc.collect()
        print(f"{i}/{len(groups)} {group[0]['editor']} {len(sky)} panes",flush=True)
    if buildings.missing:
        raise ValueError(f"Missing building meshes: {sorted(buildings.missing)}")
    return roof, sky


def report(rows, exterior):
    lines = ['# Expansion windows', '',
             'Counts include mutually exclusive house layouts. Only built walls can display glass. '
             'The street table uses the same construction conditions as the interior. '
             'Flat roofs leave the upper windows clear. Tall side wings close both levels. '
             'The narrow towers leave the bays open.', '',
             '| Expansion | Interior | Two-way sections | Inside only |',
             '|---|---|---:|---:|']
    for index, name, module in MODULES:
        group = [r for r in rows if int(r['cell'],16) >> 24 == index]
        for editor in sorted({r['editor'] for r in group}):
            counts = Counter(r['status'] for r in group if r['editor']==editor)
            lines.append(f"| {name} | {NAMES.get(editor,editor)} | {counts['candidate']} | {counts['outward']} |")
    lines.extend(['', 'Each homestead has 32 distinct pane positions across its possible layouts. '
                  'A wall can have multiple references in the master file, depending on what was built.', '',
                  'Openings without a matching street pane use the room-side projection only. '
                  'Unmatched surfaces, decorative trim, open arches and opaque walls keep their original appearance. '
                  'All measurements use the original architecture. Replacements may change the fit.', '',
                  f"The exterior shell checks classified {sum(r[-1]=='open' for r in exterior)} as open and "
                  f"{sum(r[-1]=='partial' for r in exterior)} as partially obstructed. "
                  'These are offline checks, including the conditional wall variants.'])
    return '\n'.join(lines)+'\n'


def write(folder, name, header, rows):
    with (folder/(name+'.tsv')).open('w', encoding='ascii', newline='') as stream:
        writer = csv.writer(stream, delimiter='\t', lineterminator='\n')
        writer.writerow(header)
        for row in rows:
            if len(row)!=len(header):
                raise ValueError(f'Invalid {name} field count')
            writer.writerow(row)


def generate(buildings, folder):
    rows = list(measurements(buildings))
    anchors = {street.key(r): r for r in rows if r['status']=='candidate'}
    faces = list(street.measure(buildings, rows, anchors))
    if any(face[-1]=='blocked' for face in faces):
        raise ValueError('Street table includes a fully blocked facade')
    print('Street', len(faces), Counter(face[-1] for face in faces), flush=True)
    roof, sky = exposure(buildings, rows)
    folder.mkdir(parents=True, exist_ok=True)
    write(folder, 'Windows', live.HEADER, ([r[k] for k in live.HEADER] for r in rows))
    write(folder, 'Exterior', street.HEADER, faces)
    write(folder, 'Guards', GUARDS, (guard_fields(r) for r in rows if r['cell'].startswith('03')))
    write(folder, 'Shelter', weather.HEADER, ([*key(r), *roof[key(r)]] for r in rows))
    write(folder, 'Sun', weather.KEY+['visibility'], ([*key(r), sky[key(r)]] for r in rows))
    (folder/'Coverage.md').write_text(report(rows, faces), encoding='utf-8', newline='\n')


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('--data', type=Path, required=True)
    cli.add_argument('--pynifly', type=Path)
    cli.add_argument('--out', type=Path, default=weather.GENERATED/'Expansions')
    args = cli.parse_args()
    if args.pynifly:
        sys.path.insert(0, str(args.pynifly.resolve()))
    with tempfile.TemporaryDirectory() as scratch:
        buildings = weather.Buildings(args.data, Path(scratch), expansions=True)
        generate(buildings, args.out)


if __name__ == '__main__':
    main()
