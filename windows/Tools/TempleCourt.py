# SPDX-License-Identifier: GPL-3.0-or-later
"""Move four outward cameras clear of the Temple of the Divines masonry.

The transept and court differ in size between cells. Use the two side
windows over the entrance and the flank of the temple for the lower views.
The two sections of the high court window are fitted in ExtraHomes.
"""
import argparse
from pathlib import Path

# Room key, exterior camera position and direction, sky transmission,
# and local precipitation measured at that position.
FITS = {
    ('00016A02', '00065BA9', '808.8503000', '-224.0002315', '393.9933382'): (
        ('-57435.3709188', '110790.4143776', '-7256.0000000', '0.7071068', '-0.7071068'),
        '000AFFFFFFFFFFFFF000EFFFFFFFFFFFFF000FFFFFFFFFFFFFF000FFFFFFFFFFFFFF000FFFFFFFFFFFFFF335FFFFFFFFFFFFFFDEFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFF',
        ('1.000', '1.000', 'open', '0', '0.0', '1.000', '0008E2E0')),
    ('00016A02', '0006630F', '959.9998085', '-360.8503600', '393.9933682'): (
        ('-58918.8809454', '110803.1423320', '-7360.0000000', '-0.7071068', '-0.7071068'),
        '000000000000000000000001AFFFA00000000000FFFFFF00100000000FFFFFF30FFF000000FFFFFFFFFFF11370BFFFFFFFFFFFBCEFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFF',
        ('1.000', '1.000', 'open', '0', '0.0', '1.000', '0008E2E0')),
    ('00016A02', '0006630F', '960.0003015', '-375.1501500', '393.9933682'): (
        ('-58556.8422814', '110441.1036522', '-7360.0000000', '-0.7071068', '-0.7071068'),
        '0000000000000000000000FFFF5000000000000FFFFF000000012F00FFFFFF000000FFF05FFFFFF810000FFFFFFFFFFFFD6210FFFFFFFFFFFFFFDBAFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFF',
        ('1.000', '1.000', 'open', '0', '0.0', '1.000', '0008E2E0')),
    ('00016A02', '000D8290', '2536.8499100', '351.9997985', '393.9934676'): (
        ('-57284.7571713', '110933.9570508', '-7350.0000000', '0.7071068', '-0.7071068'),
        '00BFFFFFFFFFFFFFF00EFFFFFFFFFFFFFF00FFFFFFFFFFFFFFF00FFFFFFFFFFFFFFF60FFFFFFFFFFFFFFFFEFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFF',
        ('1.000', '1.000', 'open', '0', '0.0', '1.000', '0008E2E0')),
}


def generate(source, output):
    source, output = Path(source), Path(output)
    if source.resolve() == output.resolve():
        raise ValueError('Use a separate output directory')
    output.mkdir(parents=True, exist_ok=True)
    for table in ('Windows','Shelter','Sun'):
        name=table+'.tsv'
        lines=(source/name).read_bytes().splitlines(keepends=True)
        seen=set()
        for i,line in enumerate(lines[1:],1):
            cols=line.decode('ascii').rstrip('\r\n').split('\t')
            key=tuple(cols[0:1]+cols[3:4]+cols[5:8]) if table=='Windows' else tuple(cols[:5])
            if key not in FITS:
                continue
            if key in seen:
                raise ValueError('Duplicate Temple opening')
            seen.add(key)
            position,sun,weather=FITS[key]
            if table=='Windows':
                if cols[18]!='outward' or cols[1:3]!=['00016B4A','00037F3E']:
                    raise ValueError('Unexpected Temple pairing')
                cols[12:17]=position
            elif table=='Sun':
                cols[5]=sun
            else:
                cols[5:]=weather
            lines[i]=('\t'.join(cols)+'\n').encode('ascii')
        if seen!=set(FITS):
            raise ValueError('Missing Temple openings in '+name)
        (output/name).write_bytes(b''.join(lines))
    (output/'Exterior.tsv').write_bytes((source/'Exterior.tsv').read_bytes())
    print('Moved four Temple views clear of the original shell.')


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source',type=Path)
    parser.add_argument('output',type=Path)
    args=parser.parse_args()
    generate(args.source,args.output)
