# SPDX-License-Identifier: GPL-3.0-or-later
"""Cover the foot of the Solitude leaded arches and fit the upper lights.

Apply after FinishTowns. Keep the last strip of stone visible at the sill and
leave the upper divider and four tracery openings where they sit in the mesh.
"""
from pathlib import Path
import argparse
import csv
from decimal import Decimal as D

LOWER = {
    '0007208D': '00071FFE',
    '0007208F': '00071FFE',
    '00072096': '00071FFE',
    '0007DD77': '0007DCFC',
    '0007C992': '0007C98B',
    '0007DD39': '0007DCFC',
}
UPPER = {'000720C6', '00072129', '00072157'}
TABLES = ('Windows','Exterior','Shelter','Sun')


def key(row):
    return tuple(row[k] for k in ('cell','ref','x','y','z'))


def require(ok, message):
    if not ok:
        raise ValueError(message)


def load(source):
    data={}
    for name in TABLES:
        with (Path(source)/(name+'.tsv')).open(encoding='utf-8-sig',newline='') as stream:
            data[name]=list(csv.DictReader(stream, delimiter='\t'))
    return data


def check(data):
    ids=set(map(key,data['Windows']))
    for name in ('Windows','Shelter','Sun'):
        require(len(data[name])==len(ids) and set(map(key,data[name]))==ids,
                'Unmatched or duplicate keys in '+name)
    exteriors=[key(r) for r in data['Exterior'] if r['ref'] in LOWER or r['ref'] in UPPER]
    require(len(exteriors)==2 and {k[1] for k in exteriors}=={'0007C992','0007DD39'}
            and set(exteriors)<=ids,'Unexpected street pairings')


def update(data):
    check(data)
    shifts={}
    seen=set()
    paired={key(row) for row in data['Exterior']}
    for row in data['Windows']:
        ref=row['ref']
        if ref not in LOWER and ref not in UPPER:
            continue
        require((ref not in seen or ref=='0007C992') and row['cell']==LOWER.get(ref,'00071FFE') and
                row['status'] in ('outward','candidate') and row['material']=='clear' and
                D(row['ref_scale'])==1, 'Unexpected window '+ref)
        require((row['status']=='candidate') == (key(row) in paired),'Pair mismatch '+ref)
        seen.add(ref)
        if ref in LOWER:
            # Keep the four lights and their divider fixed. On SMdCWinSol05
            # the lower edge lies 35.79 below the initial centre. The
            # Embassy variants have the same divider and a 36.24–36.28 foot.
            model={'0007C992':'0007F368','0007DD39':'0007DDB2'}.get(ref,'0006E8F7')
            w,h={'0007F368':(33.12,53.89),'0007DDB2':(32.65,53.84)}.get(model,(32.25,53.18))
            require(row['base']==model and abs(float(row['w'])-w)<.01 and
                    abs(float(row['h'])-h)<.01,'Unexpected lower bounds '+ref)
            dz=D('-3.1')
            shifts[key(row)]=format(D(row['z'])+dz,'.7f')
            row['z']=shifts[key(row)]
            # Preserve the world-space camera transform at the original scale.
            row['Z']=format(D(row['Z'])+dz*D(row['scale']),'.7f')
            row['w']='58.0000000'
            row['h']='64.4000000'
        else:
            # SMdCWinSol04 has a straight 66 x 150 glass sheet.
            require(row['base']=='0006D724' and row['w']=='59.9995100' and
                    row['h']=='141.9965900','Unexpected upper bounds '+ref)
            row['w']='64.0000000'
            row['h']='148.0000000'
    require(len(shifts)==7 and seen==set(LOWER)|UPPER,'Incomplete set of Solitude panes')
    for name in ('Shelter','Sun','Exterior'):
        for row in data[name]:
            if key(row) in shifts:
                row['z']=shifts[key(row)]
    check(data)


def generate(source, output):
    source,output=Path(source),Path(output)
    require(source.resolve()!=output.resolve(),'Use a separate output directory')
    data=load(source)
    update(data)
    output.mkdir(parents=True,exist_ok=True)
    for name in TABLES:
        path=output/(name+'.tsv')
        with path.open('w',encoding='utf-8',newline='') as stream:
            writer=csv.DictWriter(stream,fieldnames=data[name][0].keys(),delimiter='\t',lineterminator='\n')
            writer.writeheader()
            writer.writerows(data[name])
    print('Fitted seven lower Solitude and Embassy tracery arches and three upper lights.')


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source',type=Path)
    parser.add_argument('output',type=Path)
    args=parser.parse_args()
    generate(args.source,args.output)
