"""Summarize measured glass by interior without counting decorative fragments as windows."""
from collections import Counter
from pathlib import Path
import argparse

from BuildWindows import GENERATED, read


def report(folder):
    live = list(read(folder/'Windows.tsv'))
    survey = {r['cell']: r['editor'] for r in read(folder/'Discovery.tsv') if int(r['cell'], 16)}
    inside = Counter(r['cell'] for r in live)
    outward = Counter(r['cell'] for r in live if r['status'] == 'outward')
    street = Counter(r['cell'] for r in read(folder/'Exterior.tsv') if r['status'] == 'candidate')
    confirmed = Counter(r['cell'] for r in live if r['status'] == 'verified')
    missing = sorted(survey[k] for k in survey.keys()-inside.keys())
    if not inside.keys() <= survey.keys() or not street.keys() <= inside.keys():
        raise ValueError("Unknown interior in live table")
    lines = [
        '# Windows NG coverage', '',
        f'The preview maps {inside.total():,} glass sections in {len(inside)} of the {len(survey)} interiors '
        'identified by the Skyrim.esm survey. Multiple sections can share a single frame.', '',
        f'{inside.total()-outward.total():,} sections have a matching exterior opening. '
        f'These occupy {street.total():,} street-facing panes across {len(street)} interiors, '
        'including eleven transoms with three panes each. '
        f'The remaining {outward.total():,} sections look out only. '
        'They use the measured wall of the building and leave its exterior model intact.', '',
        'This is a map of the preview data. Each room can still contain uncovered windows. '
        'The verified column counts room-side panes individually inspected in the earlier game tests. '
        'The new geometry was checked offline. '
        'Trim, unsafe cutouts, buried or obstructed glass and surfaces with no reliable projection stay unchanged. '
        'The survey excludes interiors without direct outdoor doors, dungeons, jails, test rooms, DLC and plugins.', '',
    ]
    if missing:
        lines += ['Unmapped survey entries include ' + ', '.join(missing) + '.', '']
    lines += ['| Interior | Room sections | Look out only | Exterior panes | Verified |',
              '|---|---:|---:|---:|---:|']
    for cell, editor in sorted(survey.items(), key=lambda r: r[1].lower()):
        lines.append(f'| {editor} | {inside[cell]} | {outward[cell]} | {street[cell]} | {confirmed[cell]} |')
    return '\n'.join(lines)+'\n'


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--folder', type=Path, default=GENERATED)
    folder = parser.parse_args().folder
    (folder/'Coverage.md').write_text(report(folder), encoding='utf-8', newline='\n')
