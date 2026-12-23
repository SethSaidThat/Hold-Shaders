"""Check the survey and assemble game files for Windows NG."""
# SPDX-License-Identifier: GPL-3.0-or-later
import argparse
import csv
import math
from pathlib import Path
import re
import shutil
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE
TABLE = ROOT / 'Generated/Windows.tsv'
PANE_KEY = ('cell', 'ref', 'x', 'y', 'z')
# WindowSun.py writes 13 altitude rows, each with 17 azimuth samples.
SUN_GRID = re.compile(r'[0-9A-F]{221}')
SUN_SOURCES = ('WindowSun.py', 'WindowShelter.py', 'FindWindows.py', 'WhiterunWindows.py')
TOOL_SOURCES = (*SUN_SOURCES, 'BuildWindows.py', 'WindowExterior.py', 'ExpandWindows.py',
                'CityWindows.py', 'CapitalWindows.py', 'HighHrothgar.py', 'BluePalace.py', 'SeverioWindows.py', 'RuralWindows.py', 'OutwardWindows.py',
                'WindowCoverage.py', 'ExpansionWindows.py', 'DawnguardWindows.py',
                'HearthWindows.py', 'SolstheimWindows.py')
MASTERS = ('Skyrim.esm', 'Update.esm', 'Dawnguard.esm', 'HearthFires.esm', 'Dragonborn.esm')
GUARDS = [*PANE_KEY, 'owner'] + [f'block{i}' for i in range(1,7)]


def master_id(value):
    if not re.fullmatch(r'0[0-4][0-9A-F]{6}', value) or value[2:] == '000000':
        raise ValueError(f'Unrecognized master or local form ID {value}')
    return MASTERS[int(value[:2], 16)], value[2:]


def validate_guards(path, panes):
    houses = {identity(r) for r in panes if r['cell'].startswith('03')}
    if not houses and not path.exists():
        return
    with path.open(encoding='ascii', newline='') as stream:
        data = csv.DictReader(stream, delimiter='\t')
        if data.fieldnames != GUARDS:
            raise ValueError('Invalid Hearthfire guard header')
        for r in data:
            k = identity(r)
            if k not in houses:
                raise ValueError(f'Duplicate or unknown Hearthfire guard {k}')
            houses.remove(k)
            refs = [r['owner']] + [r[f'block{i}'] for i in range(1,7) if r[f'block{i}'] != '00000000']
            if len(refs) != len(set(refs)) or any(master_id(v)[0] != MASTERS[3] for v in refs):
                raise ValueError(f'Invalid Hearthfire owner or blocked wing at {k}')
    if houses:
        raise ValueError('Missing Hearthfire enable conditions')


def combine(table, expansion, target):
    for name in ('Windows.tsv', 'Exterior.tsv', 'Sun.tsv', 'Shelter.tsv'):
        base = (table if name == 'Windows.tsv' else table.with_name(name)).read_bytes()
        extra = (expansion/name).read_bytes()
        if not base.endswith(b'\n') or base.splitlines()[0] != extra.splitlines()[0]:
            raise ValueError(f'Mismatched expansion table {name}')
        (target/name).write_bytes(base + extra.partition(b'\n')[2])
    shutil.copy2(expansion/'Guards.tsv', target/'Guards.tsv')
EXTERIOR_HEADER = [*PANE_KEY, *(
    'world shell base X Y Z NX NY W H bias style status shell_x shell_y shell_z '
    'shell_rx shell_ry shell_rz shell_scale u0 u1 reason').split()]
# Whiterun roof windows span three lights separated by wooden stiles.
TRIPLE_BASES = {0x5D610, 0x6175E, 0x61761, 0x61762}


def identity(row):
    return tuple(row[k] for k in PANE_KEY)


def exterior_openings(panes):
    """Select the room panes that anchor street views, including shared arches."""
    expected = {}
    grids = {}
    for pane in panes:
        if pane.get('status') == 'outward':
            continue
        if pane['cell'] == '00016A0C' and pane['base'] in ('0006ABB2', '0006AD33', '0006D7CF'):
            grids.setdefault((pane['ref'], pane['base']), []).append(pane)
        else:
            expected[identity(pane)] = pane

    # Tools/CollegeGrids.py pairs two street arches with either two 4x4
    # grids (walls and stair) or one 4x4 grid (gable). The second course
    # supplies the anchors. Rank the columns along the interior wall so
    # sorting the survey, or facing the other way, cannot swap the panes.
    for (ref, base), panes_in_wall in grids.items():
        width, anchors = (4, (1, 2)) if base == '0006D7CF' else (8, (2, 6))
        grid = {}
        for pane in panes_in_wall:
            along = float(pane['nx'])*float(pane['y']) - float(pane['ny'])*float(pane['x'])
            site = round(along, 2), round(float(pane['z']), 2)
            if pane['material'] != 'clear' or site in grid or not all(map(math.isfinite, site)):
                raise ValueError(f'Invalid Bards College grid at {ref}')
            grid[site] = pane
        columns = sorted({x for x, _ in grid})
        courses = sorted({z for _, z in grid})
        if len(columns) != width or len(courses) != 4 or len(grid) != width*4:
            raise ValueError(f'Incomplete Bards College grid at {ref}')
        for col in anchors:
            pane = grid[columns[col], courses[1]]
            expected[identity(pane)] = pane
    return expected


def paired_shells(room):
    # Tools/RemeasureWhiterun.py maps 13 panes to two independent full
    # views. These are distinct from the three strips of a roof window.
    if room['material'] != 'diamond':
        return None
    ref = room['ref']
    if room['cell'] == '000165A3' and room['base'] == '000D06CD':
        if ref == '000DCAF4':
            return ('00056AC0', '00056AC0')
        # Only the middle light on each side also faces the high transom.
        if ref in ('00087803', '00087809') and abs(float(room['y']) - 256) < 1:
            return ('00056ABF', '00056ABF')
    if room['cell'] == '00080C6A' and room['base'] == '00087801':
        if ref == '0002FA91':
            return ('0008FC42', '0008FC42')
        if ref in ('0002FA7F', '00099F30', '0002FD2F', '0002FD2C',
                   '0002FA8F', '0002FA90', '0002FA83', '0002FA85'):
            return ('00056AC2', '0008FC42')
    return None


def validate_sun(sun, expected):
    if not sun.is_file():
        raise ValueError('Missing Sun.tsv. Run Tools/WindowSun.py first')
    remaining = set(expected)
    with sun.open(encoding='ascii', newline='') as stream:
        rows = csv.reader(stream, delimiter='\t', quoting=csv.QUOTE_NONE)
        if next(rows, None) != [*PANE_KEY, 'visibility']:
            raise ValueError('Invalid Sun.tsv header')
        for row in rows:
            if len(row) != len(PANE_KEY) + 1 or not SUN_GRID.fullmatch(row[-1]):
                raise ValueError(f'Sun.tsv line {rows.line_num} needs 221 uppercase hex digits')
            key = tuple(row[:-1])
            if key not in remaining:
                raise ValueError(f'Sun.tsv line {rows.line_num} has a duplicate or unknown opening')
            remaining.remove(key)
    if remaining:
        raise ValueError(f'Sun.tsv is missing {len(remaining)} opening(s)')


def validate_exterior(exterior, panes):
    if not exterior.is_file():
        raise ValueError('Missing Exterior.tsv. Run Tools/WindowExterior.py first')
    expected = exterior_openings(panes)
    sections = {}
    transforms = {}
    occupied = {}
    with exterior.open(encoding='ascii', newline='') as stream:
        rows = csv.reader(stream, delimiter='\t', quoting=csv.QUOTE_NONE)
        if next(rows, None) != EXTERIOR_HEADER:
            raise ValueError('Invalid Exterior.tsv header')
        for fields in rows:
            where = f'Exterior.tsv line {rows.line_num}'
            if len(fields) != len(EXTERIOR_HEADER) or any(not v or v.split() != [v] for v in fields):
                raise ValueError(f'{where} has invalid fields')
            row = dict(zip(EXTERIOR_HEADER, fields))
            key = identity(row)
            room = expected.get(key)
            if not room or row['style'] != room['material']:
                raise ValueError(f'{where} does not match an interior opening')
            reason = row['reason']
            if reason not in ('open', 'partial', 'blocked') or row['status'] != (
                    'skip' if reason == 'blocked' else 'candidate'):
                raise ValueError(f'{where} has invalid visibility')
            for field in ('world', 'shell', 'base'):
                master_id(row[field])
            pos = tuple(float(row[k]) for k in 'XYZ')
            shell = tuple(float(row['shell_' + k]) for k in ('x', 'y', 'z', 'rx', 'ry', 'rz', 'scale'))
            nx, ny = float(row['NX']), float(row['NY'])
            u0, u1 = float(row['u0']), float(row['u1'])
            if not (math.hypot(*pos) < 600000 and math.hypot(*shell[:3]) < 600000
                    and math.hypot(*shell[3:6]) < 600000 and 0 < shell[6] < 32
                    and abs(math.hypot(nx, ny)-1) < .01
                    and nx*float(room['NX']) + ny*float(room['NY']) > .95
                    and all(2 < float(row[k]) < 1024 for k in 'WH')
                    and 0 <= float(row['bias']) <= 6 and 0 <= u0 < u1 <= 1):
                raise ValueError(f'{where} has invalid geometry')
            transform = row['world'], row['base'], shell
            if transforms.setdefault(row['shell'], transform) != transform:
                raise ValueError(f'{where} changes the shell placement')
            site = row['world'], *(round(v, 1) for v in pos)
            # Hearthfire can replace a kit piece in exactly the same spot.
            # Only distinct references of the same house can share a site.
            variants = occupied.setdefault(site, set())
            if variants and (not row['cell'].startswith('03') or any(
                    c != row['cell'] or ref == row['ref'] for c, ref in variants)):
                raise ValueError(f'{where} assigns the same physical light more than once')
            variants.add((row['cell'], row['ref']))
            tangent = -float(room['NY'])*pos[0] + float(room['NX'])*pos[1]
            sections.setdefault(key, []).append((u0, u1, tangent, row['shell']))
    for key, room in expected.items():
        pieces = sorted(sections.get(key, []))
        pair = paired_shells(room)
        if pair:
            if (tuple(sorted(p[3] for p in pieces)) != pair
                    or any(p[:2] != (0, 1) for p in pieces)):
                raise ValueError(f'Exterior.tsv needs two full street views for {key}')
            continue
        count = 3 if room['material'] == 'diamond' and int(room['base'], 16) in TRIPLE_BASES else 1
        # Real stiles leave gaps. Overlap or reversed world order would
        # duplicate a portion of the view or swap its left and right sides.
        if (len(pieces) != count or pieces[0][0] != 0 or pieces[-1][1] != 1
                or any(a[1] > b[0] or a[2] >= b[2] or a[3] != b[3]
                       for a, b in zip(pieces, pieces[1:]))):
            raise ValueError(f'Exterior.tsv needs {count} correctly aligned section(s) for {key}')


def stage(dll, output, table, preview=False, trace=False, views=6):
    expansion = table.parent / 'Expansions'
    if expansion.is_dir():
        with tempfile.TemporaryDirectory() as temp:
            combine(table, expansion, Path(temp))
            return stage(dll, output, Path(temp)/'Windows.tsv', preview, trace, views)
    if not dll.is_file() or dll.name.lower() != 'windowsng.dll':
        raise ValueError('Supply the built WindowsNG.dll')
    if not 1 <= views <= 6:
        raise ValueError('Use a view budget of 1 to 6')
    with table.open(encoding='ascii', newline='') as stream:
        data = csv.DictReader(stream, delimiter='\t')
        if not {*PANE_KEY, 'material','ref_scale','linked','status','base','NX','NY'} <= set(data.fieldnames or []):
            raise ValueError('Run Tools/BuildWindows.py first')
        panes = list(data)
        if any(row['status'] not in ('candidate','outward','verified') for row in panes):
            raise ValueError('Unknown window status')
        for r in panes:
            for field in ('cell','ref','base','door','linked'):
                master_id(r[field])
        links = {row['linked'] for row in panes
                 if row['status'] == 'verified' or (preview and row['status'] in ('candidate','outward'))}
    if not links:
        raise ValueError('No active window pairs')
    expected = {identity(row) for row in panes}
    if len(expected) != len(panes):
        raise ValueError('Windows.tsv has duplicate openings')
    sun = table.with_name('Sun.tsv')
    validate_sun(sun, expected)
    exterior = table.with_name('Exterior.tsv')
    validate_exterior(exterior, panes)
    guards = table.with_name('Guards.tsv')
    validate_guards(guards, panes)
    shelter = table.with_name('Shelter.tsv')
    with shelter.open(encoding='ascii', newline='') as f:
        samples = list(csv.DictReader(f, delimiter='\t'))
    if len(samples) != len(expected) or {identity(r) for r in samples} != expected:
        raise ValueError('Shelter.tsv must cover every opening exactly once')
    for row in samples:
        if not all(0 <= float(row[k]) <= 1 for k in ('rain','snow')):
            raise ValueError('Invalid exposure')
        if row['cover']=='porch' and float(row['rain']) != 0:
            raise ValueError('Covered porch received rain')
    output.mkdir(parents=True, exist_ok=False)
    dest = output / 'SKSE/Plugins'
    glass = dest / 'LivingWindowsNG'
    glass.mkdir(parents=True)
    shutil.copy2(dll, dest)
    shutil.copy2(table, glass / 'Windows.tsv')
    shutil.copy2(shelter, glass / 'Shelter.tsv')
    shutil.copy2(sun, glass / 'Sun.tsv')
    shutil.copy2(exterior, glass / 'Exterior.tsv')
    if guards.exists():
        shutil.copy2(guards, glass / 'Guards.tsv')
    ini = ['[Windows]', f'Trace={int(trace)}', f'Candidates={int(preview)}', f'MaxViews={views}']
    (glass / 'Live.ini').write_bytes(('\r\n'.join(ini)+'\r\n').encode('utf-8'))
