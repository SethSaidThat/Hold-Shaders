"""Build one Windows NG download using the survey shipped with this source."""
# SPDX-License-Identifier: GPL-3.0-or-later
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED, ZipInfo
from tempfile import TemporaryDirectory
import argparse
import csv
import struct
import hashlib
import pefile

from SourceNames import normalize
import StageLive

HERE = Path(__file__).resolve().parent
ARCHIVE = 'Windows NG-1.1.2.zip'


def survey_order(name, data):
    """Retain the tested draw order when combining the bundled desktop tables."""
    path = HERE / 'Generated' / 'Order' / (name + '.txt')
    if not path.is_file():
        return data
    rows = data.splitlines(keepends=True)
    digest, *positions = path.read_text(encoding='ascii').splitlines()
    if hashlib.sha256(data).hexdigest() != digest:
        return data  # A rebuilt survey has its own row order.
    order = [int(i) for i in positions]
    if sorted(order) != list(range(1, len(rows))):
        raise ValueError('Invalid row order for ' + name)
    return rows[0] + b''.join(rows[i] for i in order)


def assemble(dll, output):
    data = normalize(dll.read_bytes())
    pe = pefile.PE(data=data, fast_load=True)
    pe.parse_data_directories(directories=[0])
    exports = {s.name: s.address for s in pe.DIRECTORY_ENTRY_EXPORT.symbols}
    if not all(b'SKSEPlugin_' + key in exports for key in (b'Query', b'Load', b'Version')):
        raise ValueError('Incomplete SKSE exports')
    version = pe.get_data(exports[b'SKSEPlugin_Version'], 0x350)
    if struct.unpack_from('<I', version, 4)[0] != 0x01010020 or version[8:18] != b'WindowsNG\0':
        raise ValueError('Expected Windows NG 1.1.2')
    if sorted(exports) != sorted([b'SKSEPlugin_Query', b'SKSEPlugin_Load', b'SKSEPlugin_Version']):
        raise ValueError('Unexpected public interface')
    if b'Windows NG | window renderer' not in data or b'Windows NG: sharing live scenes with Open World' not in data:
        raise ValueError('Missing renderer')
    hosts = set(struct.unpack_from('<16I', version, 0x30c)) - {0}
    expected_hosts = {0x10613e0, 0x1061430, 0x1061560, 0x1061610, 0x1062750, 0x1062800, 0x1062931, 0x10646a0, 0x1064920, 0x10649b1, 0x1070630, 0x1070680}
    if hosts - {0x01000000} != expected_hosts:  # CommonLib fills unused entries with VersionNumber{}.
        raise ValueError('Unexpected desktop runtime list')
    files = {'SKSE/Plugins/WindowsNG.dll':data}
    with TemporaryDirectory() as tmp:
        stage = Path(tmp)/'Windows NG'
        StageLive.stage(dll, stage, HERE/'Generated'/'Windows.tsv', preview=True)
        for path in (stage/'SKSE/Plugins/LivingWindowsNG').rglob('*'):
            if path.is_file():
                content = path.read_bytes()
                if path.suffix == '.tsv':
                    content = survey_order(path.name, content)
                files[path.relative_to(stage).as_posix()] = content
    docs = 'Docs/Windows NG/'
    files['SKSE/Plugins/LivingWindowsNG/Version.tsv'] = (HERE/'Patcher/Version.tsv').read_bytes()
    patch = '00-WindowShadowsUltimate'
    for table in ('Windows', 'Shelter', 'Sun', 'Version', 'Plugins'):
        path = HERE / 'Generated' / 'Patches' / patch / (table + '.tsv')
        files['SKSE/Plugins/LivingWindowsNG/Patches/' + patch + '/' + path.name] = path.read_bytes()
    aliases = '81-ArchAliases'
    for name in ('Version.tsv', 'Plugins.tsv', 'ArchAliases.tsv'):
        path = HERE / 'Patcher' / 'Example' / 'Patches' / aliases / name
        files['SKSE/Plugins/LivingWindowsNG/Patches/' + aliases + '/' + name] = path.read_bytes()
    files[docs + 'WindowPatches.md'] = (HERE/'Patcher/WindowPatches.md').read_bytes()
    files[docs + 'Readme.txt'] = (HERE/'Readme.txt').read_bytes()
    files[docs + 'COPYING.txt'] = (HERE/'COPYING').read_bytes()
    notices = HERE/'Notices'/'Live'
    for f in notices.rglob('*'):
        if f.is_file() and f.name != 'SeamlessSkyrim-LICENSE.txt':
            files[docs + 'Notices/' + f.relative_to(notices).as_posix()] = f.read_bytes()
    output.mkdir(exist_ok=True, parents=True)
    archive = output/ARCHIVE
    with ZipFile(archive, 'x') as z:
        for path, data in sorted(files.items()):
            entry = ZipInfo(path, (2026, 12, 22, 0, 0, 0))
            entry.create_system = 0
            entry.external_attr = 0x20
            z.writestr(entry, data, compress_type=ZIP_DEFLATED, compresslevel=9)
    with ZipFile(archive) as z:
        if z.testzip() or z.namelist() != sorted(files) or any(z.read(k)!=v for k,v in files.items()):
            raise RuntimeError('ZIP verification failed')
        rows = list(csv.DictReader(z.read('SKSE/Plugins/LivingWindowsNG/Windows.tsv').decode('ascii').splitlines(), delimiter='\t'))
        expected = (4371, 185)
        if (len(rows), len({r['cell'] for r in rows})) != expected:
            raise RuntimeError('Unexpected window data')
    print(archive)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('dll', type=Path, help='Release build of WindowsNG.dll')
    parser.add_argument('output', type=Path, help='New or empty output directory')
    assemble(**vars(parser.parse_args()))

