# SPDX-License-Identifier: GPL-3.0-or-later
"""Read live window tables in an isolated Windows test process.

From an x64 Visual Studio developer prompt run python Tests/WindowBank.py.
Optional --before points to an earlier Live/src to compare the unpatched bank.
Optional --tables accepts a staged LivingWindowsNG directory or Generated.
Requires Python 3.9+ and C++20.
"""
import argparse
import csv
import shutil
import subprocess
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOM_SECTIONS, STREET_SECTIONS = 4371, 3418
TABLES = ('Windows', 'Exterior', 'Sun', 'Shelter', 'Guards')
NAMES = '05\tExample.esp\n06\tLight.esp\n'
SECOND = '05\tOther.esm\n06\tListed.esl\n'
INI = '[Windows]\nTrace=0\nCandidates=1\nMaxViews=6\n'


def compile_bank(src, target, *, previous=False):
    exe = target.with_suffix('.exe')
    subprocess.run([
        'cl', '/nologo', '/std:c++latest', '/EHsc', '/Od', '/MD', '/utf-8',
        *(['/DWINDOWS_NG_PREVIOUS'] if previous else []),
        '/I' + str(src), '/I' + str(src / 'Portal'),
        '/Fo' + str(target.with_suffix('.obj')), '/Fe' + str(exe),
        str(HERE / 'WindowBank.cpp')
    ], cwd=target.parent, check=True)
    return exe


def read_bank(exe, folder, *args):
    # Paths::PluginDirectory uses the executable directory, like an SKSE plugin.
    copy = folder.parent / exe.name
    if not copy.exists():
        shutil.copyfile(exe, copy)
    result = subprocess.run([str(copy), *args], cwd=folder.parent, capture_output=True, timeout=45)
    if result.returncode:
        raise RuntimeError(f'{folder} exited {result.returncode}\n{result.stderr.decode(errors="replace")}')
    return result.stdout.splitlines()


def metadata(path, plugins='', version='1'):
    if version is not None:
        (path / 'Version.tsv').write_text(f'format\tversion\nWindowsNG\t{version}\n', encoding='utf-8')
    if plugins:
        (path / 'Plugins.tsv').write_text('prefix\tplugin\n' + plugins, encoding='utf-8')


def patch(root, name, plugins='', version='1'):
    path = root / 'Patches' / name
    path.mkdir(parents=True)
    metadata(path, plugins, version)
    return path


def counts(rows):
    return tuple(sum(row.startswith(side) for row in rows) for side in (b'W\t', b'E\t'))


def select(rows, side, cell, ref=None):
    prefix = f'{side}\t{cell:x}\t'
    if ref is not None:
        prefix += f'{ref:x}\t'
    return [r.decode('ascii').split('\t') for r in rows if r.startswith(prefix.encode())]


def one(*args):
    found = select(*args)
    assert len(found) == 1, (args[1:], len(found))
    return found[0]


def ids(row, start, end):
    return tuple(int(field, 16) for field in row[start:end])


class Fixture:
    """Start from a real measured pane and keep the release table headers."""

    def __init__(self, directory, tables):
        self.directory = directory
        self.data = {}
        self.templates = {}
        expansion = tables / 'Expansions'
        for name in TABLES:
            path = tables / (name + '.tsv')
            if expansion.is_dir():
                extra = (expansion / path.name).read_bytes()
                self.data[name] = extra if name == 'Guards' else path.read_bytes() + extra.partition(b'\n')[2]
            else:
                self.data[name] = path.read_bytes()
            rows = csv.DictReader(self.data[name].decode('utf-8-sig').splitlines(), delimiter='\t')
            self.templates[name] = next(rows)
            if name == 'Exterior':
                # The first roof window at Belethor's is split by two vertical stiles.
                self.roof = next(r for r in rows if r['ref'] == '0005D612')
        self.templates['Remove'] = {k: self.templates['Windows'][k] for k in ('cell', 'ref', 'x', 'y', 'z')}

    def root(self, name, full=False):
        path = self.directory / name / 'LivingWindowsNG'
        path.mkdir(parents=True)
        (path / 'Live.ini').write_text(INI, encoding='ascii')
        if full:
            for tab, data in self.data.items():
                (path / (tab + '.tsv')).write_bytes(data)
        return path

    def put(self, path, table, *rows):
        template = self.templates[table]
        with (path / (table + '.tsv')).open('w', encoding='utf-8', newline='') as output:
            writer = csv.DictWriter(output, fieldnames=list(template), delimiter='\t')
            writer.writeheader()
            for row in rows:
                writer.writerow(template | row)

    def pane(self, path):
        key = dict(cell='05ABCDEF', ref='06000FFF')
        self.put(path, 'Windows', key | dict(door='05005678', linked='06000800', base='05000ABC'))
        self.put(path, 'Exterior', key | dict(world='05000A01', shell='06000112', base='05000A02'))
        self.put(path, 'Shelter', key | dict(rain='.625', snow='.375', cover='open', shell='06000112'))
        self.put(path, 'Sun', key | dict(visibility='F' * 221))
        position = {name: self.templates['Windows'][name] for name in 'xyz'}
        self.put(path, 'Guards', key | position | dict(
            owner='06000113', block1='0500055A', block2='06000801', block3='00000000',
            block4='00000000', block5='00000000', block6='00000000'))

    def example(self, path):
        # The fictional shop's replacement pane sits 32 units higher.
        self.pane(path)
        self.put(path, 'Remove', dict(cell='05ABCDEF', ref='06000FFF', z='155.5000000'))


def check_pane(rows, full, light):
    cell, ref = full + 0xABCDEF, light + 0xFFF
    w = one(rows, 'W', cell, ref)
    e = one(rows, 'E', cell, ref)
    assert ids(w, 6, 11) == (full + 0x5678, light + 0x800, full + 0xABC, 0, 0), w
    assert ids(e, 6, 11) == (light + 0x800, full + 0x5678, full + 0xA02, full + 0xA01, light + 0x112), e
    for row in (w, e):
        assert ids(row, 11, 18) == (light + 0x113, full + 0x55A, light + 0x801, 0, 0, 0, 0), row
        assert row[18:23] == ['0.625', '0.375', '1', '0', '1'], row
        assert row[-1] == 'F' * 221, row


def test_base(f, exe, previous):
    path = f.root('original', full=True)
    initial = read_bank(exe, path, "--arches")
    assert counts(initial) == (ROOM_SECTIONS, STREET_SECTIONS), counts(initial)
    if previous:
        assert initial == read_bank(previous, path), 'Unpatched live bank changed'
        print('PASS identical unpatched rows, fitted transforms, mappings and guard data')
    metadata(path)
    assert initial == read_bank(exe, path), 'Version file changed a base pane'
    print(f'PASS version 1 and unversioned root, {ROOM_SECTIONS} interior panes and {STREET_SECTIONS} street sections')


def test_wsu(f, exe, tables):
    root = f.root('wsu', full=True)
    initial = read_bank(exe, root)
    folder = Path('Patches') / '00-WindowShadowsUltimate'
    shutil.copytree(tables / folder, root / folder)
    assert read_bank(exe, root) == initial, 'WSU changes the bank even when its plugin is absent'
    rows = read_bank(exe, root, '--wsu')
    assert counts(rows) == (ROOM_SECTIONS + 144, STREET_SECTIONS), counts(rows)
    for bank in (initial, rows):
        for side in ('W', 'E'):
            assert not select(bank, side, 0x04018F4B, 0x0402C783), 'USSEP disables this duplicate wall'
            for cell, ref, count in [(0x04018F4B, 0x0402C7C5, 2), (0xDB070, 0xDDDFB, 6)]:
                panes = select(bank, side, cell, ref)
                assert len(panes) == count, (side, hex(ref), len(panes))
                assert all(r[20] == '1' and len(r[-1]) == 221 and r[-1] != '0' * 221 for r in panes)
    print("PASS Skaal Great Hall and Lund's Hut, both sides with and without USSEP and WSU")
    for ref in range(0xE867A41B, 0xE867A423):
        panes = select(rows, 'W', 0x1677C, ref)
        assert len(panes) == 18, (hex(ref), len(panes))
        assert all(p[18:21] == ['1', '1', '1'] and p[-1] == 'F' * 221 for p in panes)
    assert sorted(r for r in rows if not r.startswith(b'W\t1677c\te867a4')) == sorted(initial)
    print('PASS WSU absent, 144 sloped Palace panes with WSU, mirrored corners, exposure and unchanged street')


def test_packs(f, exe):
    root = f.root('multiple', full=True)
    metadata(root)
    f.pane(patch(root, '20 Separate', SECOND))
    f.pane(patch(root, '10 Example', NAMES))
    f.put(patch(root, '05 Older', NAMES), 'Exterior', dict(shell='05000987'))
    # Interleave one span replacing three with three spans replacing one.
    f.put(patch(root, '30 Exterior', NAMES), 'Exterior',
          dict(shell='06000011', u0='.75', u1='1'),
          f.roof | dict(shell='05000022', u0='0', u1='1'),
          dict(shell='06000011', u0='0', u1='.25'),
          dict(shell='06000011', u0='.35', u1='.65'))
    f.put(patch(root, '40 Missing', '05\tMissing.esp\n'), 'Exterior', dict(shell='05000033'))
    f.put(patch(root, '50 Future', NAMES, '9'), 'Exterior', dict(shell='05000044'))
    rows = read_bank(exe, root)
    assert counts(rows) == (ROOM_SECTIONS + 2, STREET_SECTIONS + 2), counts(rows)
    check_pane(rows, 0x35000000, 0xFE45A000)
    check_pane(rows, 0x87000000, 0xFE000000)
    spans = select(rows, 'E', 0x165B3, 0x5D210)
    assert all(int(r[10], 16) == 0xFE45A011 for r in spans), spans
    intervals = sorted((round(float(r[21]), 4), round(float(r[22]), 4)) for r in spans)
    assert intervals == [(0., .25), (.35, .65), (.75, 1.)], intervals
    roof = one(rows, 'E', 0x165B3, 0x5D612)
    assert roof[10] == '35000022' and roof[21:23] == ['0', '1'], roof
    print('PASS pack-local prefixes, ESP, ESM, ESL, light ESP, guards, exterior split replacement')


def test_manifests(f, exe):
    for tag, version in [('unversioned', None), ('versioned', '1')]:
        root = f.root(tag)
        metadata(root, NAMES, version)
        f.pane(root)
        rows = read_bank(exe, root)
        assert counts(rows) == (1, 1), (tag, counts(rows))
        check_pane(rows, 0x35000000, 0xFE45A000)
    root = f.root('spaces')
    f.pane(patch(root, '01 Mod Name', '05\tHouse With Spaces.esp\n06\tLight.esp\n', None))
    check_pane(read_bank(exe, root), 0x29000000, 0xFE45A000)
    print('PASS optional version metadata, root plugin mapping, filenames with spaces')


def test_invalid(f, exe):
    root = f.root('invalid')
    f.put(root, 'Windows', {})
    f.put(root, 'Exterior', {})
    bad = patch(root, 'missing', NAMES + '07\tMissing.esm\n')
    refs = ('06001000', '06000000', '05000000', '07000103', '08000500', 'FE123123', 'FF000888')
    f.put(bad, 'Windows', *[dict(ref=ref) for ref in refs])
    f.put(bad, 'Exterior', dict(shell='06001000'))
    for version in ('17', 'NaN'):
        f.put(patch(root, version, NAMES, version), 'Windows', dict(ref='05000444'))
    for prefix in ('00', '04', '05', 'FE', 'FF'):
        manifest = NAMES + prefix + '\tOther.esm\n'
        f.put(patch(root, 'reserved-' + prefix, manifest), 'Windows', dict(ref='00000457'))
    f.put(patch(root, 'path', '05\t../Example.esp\n'), 'Windows', dict(ref='00000458'))
    # Unavailable files affect only references to that file.
    f.put(patch(root, 'mixed', NAMES + '07\tMissing.esm\n'), 'Windows',
          dict(ref='05000456'), dict(ref='07000456'))
    rows = read_bank(exe, root)
    assert counts(rows) == (2, 1), counts(rows)
    assert one(rows, 'E', 0x165B3)[10] == '1bf79'
    one(rows, 'W', 0x165B3, 0x35000456)
    print('PASS reserved and duplicate prefixes, absent mods, zero IDs, ESL overflow, invalid versions')


def test_overrides(f, exe):
    root = f.root('weather')
    for table in ('Windows', 'Exterior', 'Shelter', 'Sun'):
        f.put(root, table, {})
    f.put(patch(root, 'first'), 'Shelter', dict(snow='.25', rain='.75'))
    f.put(patch(root, 'second'), 'Sun', dict(visibility='A' * 221))
    rows = read_bank(exe, root)
    for side in ('W', 'E'):
        row = one(rows, side, 0x165B3)
        assert row[18:21] == ['0.75', '0.25', '1'] and row[-1] == 'A' * 221, row
    root = f.root('override')
    f.put(root, 'Windows', {})
    f.put(root, 'Exterior', {})
    f.put(patch(root, 'z-winning', NAMES), 'Windows', dict(base='05000888', w='49'))
    f.put(patch(root, 'a-first', NAMES), 'Windows', dict(base='05000999', w='54'))
    rows = read_bank(exe, root)
    assert counts(rows) == (1, 1), counts(rows)
    row = one(rows, 'W', 0x165B3)
    assert row[8] == '35000888' and row[42] == '49', row
    print('PASS weather updates on both sides, same-key interior override, deterministic priority')


def test_removals(f, exe):
    root = f.root('split', full=True)
    roof = {k: f.roof[k] for k in f.templates['Remove']}
    f.put(patch(root, '80-Renovation'), 'Remove', roof, roof)
    rows = read_bank(exe, root)
    assert counts(rows) == (ROOM_SECTIONS - 1, STREET_SECTIONS - 3), counts(rows)
    for side in ('W', 'E'):
        assert not select(rows, side, 0x165B3, 0x5D612)
        one(rows, side, 0x165B3, 0x5D210)

    # A single placed reference may carry several panes. Only one moves.
    root = f.root('move')
    for name in ('Windows', 'Exterior'):
        f.put(root, name, {}, dict(z='260'))
    move = patch(root, '80-Move')
    f.put(move, 'Remove', dict(z='187.50001'))
    f.put(move, 'Windows', dict(z='300'))
    rows = read_bank(exe, root)
    assert sorted(int(row[5]) for row in select(rows, 'W', 0x165B3)) == [26000, 30000]
    assert one(rows, 'E', 0x165B3)[5] == '26000'
    print('PASS removing one split pane, preserving adjacent panes and moving a center')

    root = f.root('reset')
    f.pane(patch(root, '01-Base', NAMES))
    f.pane(patch(root, '02-Other', SECOND))
    # The same form IDs are represented with different prefixes in each pack.
    alias = '07\tLight.esp\n08\tExample.esp\n'
    key = dict(cell='08ABCDEF', ref='07000FFF')
    repl = patch(root, '03-Replace', alias)
    f.put(repl, 'Remove', key)
    f.put(repl, 'Windows', key)
    rows = read_bank(exe, root)
    assert counts(rows) == (2, 1), counts(rows)
    row = one(rows, 'W', 0x35ABCDEF)
    assert ids(row, 11, 18) == (0,) * 7 and row[18:21] == ['0', '0', '0']
    check_pane(rows, 0x87000000, 0xFE000000)
    # Adding shelter later must not restore the old sun or guards.
    f.put(patch(root, '04-Shelter', alias), 'Shelter', key | dict(rain='.25', snow='.125'))
    row = one(read_bank(exe, root), 'W', 0x35ABCDEF)
    assert ids(row, 11, 18) == (0,) * 7 and row[18:21] == ['0.25', '0.125', '0']
    f.put(patch(root, '05-Hide', alias), 'Remove', key)
    rows = read_bank(exe, root)
    assert counts(rows) == (1, 1), counts(rows)
    check_pane(rows, 0x87000000, 0xFE000000)
    f.pane(patch(root, '06-Restore', NAMES))
    check_pane(read_bank(exe, root), 0x35000000, 0xFE45A000)
    print('PASS plugin-local keys, same-folder reset, weather, guards, later removal and restoration')

    root = f.root('bad-removals')
    f.pane(patch(root, '10-Base', NAMES))
    invalid = patch(root, '20-Invalid', NAMES + '07\tMissing.esp\n')
    old = dict(cell='05ABCDEF', ref='06000FFF')
    f.put(invalid, 'Remove', *(old | change for change in (
        dict(ref='06000000'), dict(ref='07000FFF'), dict(ref='06001FFF'), dict(z='*'),
        dict(z='187.5x'), dict(z='187.51'), dict(x='-257.3521 -631'), dict(y='nan'),
        dict(x='1e22'), dict(cell='*'), dict(cell=''))))
    f.put(patch(root, '30-Incompatible', NAMES, '9'), 'Remove', old)
    bad_header = patch(root, '40-Header', NAMES)
    (bad_header / 'Remove.tsv').write_text('cell\tref\n05ABCDEF\t06000FFF\n', encoding='ascii')
    check_pane(read_bank(exe, root), 0x35000000, 0xFE45A000)
    print('PASS malformed, unknown, unavailable and out-of-range removal keys skipped')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, default=HERE.parent / 'Live' / 'src')
    parser.add_argument('--before', type=Path)
    parser.add_argument('--tables', type=Path, default=HERE.parent / 'Generated')
    args = parser.parse_args()
    if not __debug__:
        raise SystemExit('Run Python with assertions enabled')
    with tempfile.TemporaryDirectory(prefix='WindowBank-') as work:
        directory = Path(work)
        fixture = Fixture(directory, args.tables.resolve())
        exe = compile_bank(args.source.resolve(), directory / 'current')
        previous = compile_bank(args.before.resolve(), directory / 'previous', previous=True) if args.before else None
        test_base(fixture, exe, previous)
        test_wsu(fixture, exe, args.tables.resolve())
        test_packs(fixture, exe)
        test_manifests(fixture, exe)
        test_invalid(fixture, exe)
        test_overrides(fixture, exe)
        test_removals(fixture, exe)


if __name__ == '__main__':
    main()
