# SPDX-License-Identifier: GPL-3.0-or-later
"""Fit room camera scales for eight measured groups in the town survey.

Use the directory with the four input maps and a different output directory.
The companion report sits next to the output directory, outside the maps.
Window centres and outdoor weather samples stay at their measured positions.
"""
import argparse
import csv
from pathlib import Path


# Cell, wall reference, room model and lights in each wall. For Vittoria
# Vici's corner pieces only the pair facing the same direction is affected.
GROUPS = {
    '000A6D8E': {'000BDDB2': ('00098F2E',4), '000BDDB3': ('00098F2F',4)},
    '000165B1': {'000602EB': ('0006181B',2), '000602FA': ('0006181B',2)},
    '00036ED5': {'0003EE87': ('0003EE55',2), '0003EEAB': ('0003EE55',2)},
    '000DEBCD': {'000DED0D': ('0006181B',2), '000DED1A': ('0006181B',2)},
    '04018F47': {'0402C6BF': ('0006181B',2), '0402C6CD': ('0006181B',2)},
    '04018F4A': {'0402B26A': ('0003EE55',2), '0402B26D': ('0003EE55',2)},
    '00016A07': {'0005D764': ('0005D758',1), '0005D765': ('0005D758',1)},
    '00016A0E': {'00060ADD': ('000609CC',1), '00060C1B': ('000609CC',1)},
}
NAMES = ('Windows', 'Exterior', 'Sun', 'Shelter')


def key(p):
    return tuple(p[field] for field in ('cell','ref','x','y','z'))


def require(ok, message):
    if not ok:
        raise ValueError(message)


def lateral(a,b,street):
    x,y,nx,ny = ('X','Y','NX','NY') if street else ('x','y','nx','ny')
    return (float(a[nx])*(float(b[y])-float(a[y]))
            -float(a[ny])*(float(b[x])-float(a[x])))


def update(rooms, street):
    """Update room scales in place without changing record order or identities."""
    matches = {}
    for i,p in enumerate(street,1):
        if p['ref'] in GROUPS.get(p['cell'],{}):
            require(key(p) not in matches,'Unexpected split aperture '+p['ref'])
            matches[key(p)] = i,p
    walls = {(cell,ref):[] for cell,refs in GROUPS.items() for ref in refs}
    report = []
    for j,q in enumerate(rooms,1):
        cell,ref = q['cell'],q['ref']
        if (cell,ref) not in walls or (cell=='00016A07' and float(q['ny'])<.99):
            continue
        require(key(q) in matches,'Missing reverse view '+ref)
        i,p = matches[key(q)]
        require(q['base']==GROUPS[cell][ref][0] and p['reason']=='open' and
                float(p['u0'])==0. and float(p['u1'])==1. and
                float(q['NX'])*float(p['NX'])+float(q['NY'])*float(p['NY'])>.9999,
                'Unexpected model, obstruction or normal at '+ref)
        walls[cell,ref].append((q,p))
        old = q['scale']
        if cell=='000A6D8E':
            # The two grids are closer together on the facade, but their
            # respective glazing bars have identical pitch on both sides.
            scale = 1.
            rule = 'Single grid, original pitch'
        elif cell=='00016A07':
            require(abs(float(q['w'])-float(p['W']))<.01, 'Changed upper sash '+ref)
            scale = 1.
            rule = 'Independent corner sash, equal width'
        elif cell=='00016A0E':
            # The wall across the passage is part of Solitude. Preserve the
            # true sightline and the established camera at the original glass.
            scale = float(old)
            rule = 'Existing independent sash, castle wall across lane'
        else:
            # Fit the shaft between the flared ends. The outer mouldings
            # are slightly wider than the corresponding interior lights.
            scale = min(float(p['H'])/float(q['h']),float(p['W'])/float(q['w']))
            require(.87 < scale < .88,'Unexpected lancet aspect '+ref)
            rule = 'Independent light, fit height inside outer frame'
        if abs(scale-float(old))>1e-6:
            q['scale']=f'{scale:.7f}'
        report.append(dict(building=q['editor'],cell=cell,ref=ref,inside='I'+str(j),
                           outside='E'+str(i),original=old,scale=q['scale'],fit=rule))
    for (cell,ref),group in walls.items():
        require(len(group)==GROUPS[cell][ref][1],'Unexpected pane count '+ref)
        if len(group)==4:
            for a,b in group[1:]:
                first,face=group[0]
                require(abs(lateral(first,a,False)-lateral(face,b,True))<.05 and
                        abs(float(a['z'])-float(first['z'])-float(b['Z'])+float(face['Z']))<.05,
                        'Grid pitch changed at '+ref)
    for cell,refs in GROUPS.items():
        left,right = (walls[cell,ref] for ref in refs)
        if len(left)==2:
            pairs = [left,right]
        else:
            pairs = [[left[0],right[0]]]
        for (a,b),(c,d) in pairs:
            near,far = lateral(a,c,False),lateral(b,d,True)
            require(near*far>0 and abs(near)>1.9*abs(far),'Unexpected bank order or spacing '+cell)
    return report


def generate(source,output):
    source,output=Path(source),Path(output)
    require(output.resolve()!=source.resolve(),'Use a separate output directory')
    tables={}
    for name in NAMES:
        with (source/(name+'.tsv')).open(encoding='utf-8-sig',newline='') as f:
            tables[name]=list(csv.DictReader(f,delimiter='\t'))
    ids=set(map(key,tables['Windows']))
    require(all(len(tables[n])==len(ids) and set(map(key,tables[n]))==ids
                for n in ('Windows','Sun','Shelter')),'Inconsistent weather tables')
    report=update(tables['Windows'],tables['Exterior'])
    output.mkdir(parents=True,exist_ok=True)
    for name in NAMES:
        dest=output/(name+'.tsv')
        if name!='Windows':
            dest.write_bytes((source/dest.name).read_bytes())
            continue
        write(dest,tables[name],'\t')
    write(output.with_name(output.name+'-Towns.csv'),report,',')
    print(f"{len(report)} panes checked, {sum(x['original']!=x['scale'] for x in report)} scales changed")


def write(path,rows,separator):
    with path.open('w',encoding='utf-8',newline='') as f:
        out=csv.DictWriter(f,rows[0].keys(),delimiter=separator,lineterminator='\n')
        out.writeheader()
        out.writerows(rows)


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source',type=Path)
    parser.add_argument('output',type=Path)
    args=parser.parse_args()
    generate(args.source,args.output)
