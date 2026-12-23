# SPDX-License-Identifier: GPL-3.0-or-later
"""Run from a Visual Studio x64 developer prompt with python Tests/test_arch_aliases.py."""
import csv
import shutil
import subprocess
import tempfile
from pathlib import Path

from WindowBank import Fixture, HERE, patch, read_bank


def test_arch_aliases():
    source = HERE.parent / 'Live' / 'src'
    example = HERE.parent / 'Patcher' / 'Example' / 'Patches' / '81-ArchAliases'
    with tempfile.TemporaryDirectory(prefix='ArchAliases-') as directory:
        tmp = Path(directory)
        exe = tmp / 'aliases.exe'
        subprocess.run(['cl', '/nologo', '/std:c++latest', '/EHsc', '/Od', '/MD', '/utf-8',
                        '/I' + str(source), '/I' + str(source / 'Portal'), '/Fe' + str(exe),
                        str(HERE / 'ArchAliases.cpp')], cwd=tmp, check=True)
        fixture = Fixture(tmp, HERE.parent / 'Generated')
        root = fixture.root('survey')
        panel = patch(root, '10-Geometry', "07\tJK's College of Winterhold.esp\n08\tEli_Breezehome.esp\n09\tLight.esp\n")
        # A separate survey uses different prefixes than the arch pack.
        lancets = set()
        for table, bases in (
                ('Windows', {'00083185': '0705709A', '00083187': '0705709B', '0003ED5B': '08005E06'}),
                ('Exterior', {'00083187': '09000ABC', '0003ED5B': '0002AC8B'})):
            rows = list(csv.DictReader(fixture.data[table].decode('utf-8-sig').splitlines(), delimiter='\t'))
            if table == 'Windows':
                lancets = {r['ref'] for r in rows if r['base'] in ('0003EE55', '0006181B')
                           and float(r['h']) == 61.25}
            fixture.put(panel, table, *(r | {'base': bases[r['ref']]} for r in rows if r['ref'] in bases),
                        *(r for r in rows if r['ref'] in lancets))
        read_bank(exe, root)
        shutil.copytree(example, root / 'Patches' / example.name)
        custom = patch(root, '82-Shell', '05\tOther.esm\n06\tLight.esp\n07\tMissing.esp\n08\tDawnguard.esm\n')
        (custom / 'ArchAliases.tsv').write_text(
            'base\toriginal\n0505709A\t00083171\n0505709A\t02009B7F\n06000ABC\t00105567\n'
            '06001ABC\t00083171\n08009B7F\t00083171\n00083171\t0003EE46\n'
            '06000ABC\t0505709A\n06000ABC\t00000000\n06000ABC\t00083171\textra\n'
            '0705709B\t00083171\n0000000X\t00083171\n', encoding='utf-8-sig')
        invalid = patch(root, '83-Header', '05\tLight.esp\n')
        (invalid / 'ArchAliases.tsv').write_text('original\tbase\n05000ABC\t00083171\n', encoding='ascii')
        read_bank(exe, root, 'aliases')
        print('PASS College and Breezehome arches, pointed lancets, both faces, placement, full and light aliases')


if __name__ == '__main__':
    test_arch_aliases()
