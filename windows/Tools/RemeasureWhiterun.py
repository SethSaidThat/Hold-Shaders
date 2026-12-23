"""Measure all vanilla Dragonsreach and Temple of Kynareth panes from Skyrim.esm.

Run with Python 3.10+, NumPy, SciPy, lz4, embreex, PyNifly and the accompanying
Windows NG tools. Takes the existing table directory as input and writes its
revised Windows, Exterior, Shelter and Sun tables under OUT/Stock. Do not write
directly to an active game. No original NIFs are retained.
"""
import argparse
import collections
import csv
import io
import sys
import tempfile
from collections import Counter
from dataclasses import replace
from pathlib import Path

import numpy as np
from scipy.optimize import linear_sum_assignment

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--data", type=Path, required=True, help="Stock game Data folder")
parser.add_argument("--tables", type=Path, required=True, help="Existing Windows NG tables")
parser.add_argument("--out", type=Path, required=True, help="Scratch output directory")
parser.add_argument("--tools", type=Path, default=Path(__file__).parent)
parser.add_argument("--embreex", type=Path, help="Optional embreex import folder")
parser.add_argument("--pynifly", type=Path, help="Optional directory containing the pyn package")
args = parser.parse_args()

sys.path[:0] = [str(p.resolve()) for p in (args.tools, args.embreex, args.pynifly) if p]
import FindWindows as F
import WhiterunWindows as W
import WindowSun as sun
import WindowShelter as rain
import WindowExterior as ext

data = args.data.resolve()
root = args.out.resolve()
base = args.tables.resolve()
dest = root / "Stock"
if dest == base:
    parser.error("Choose a separate output directory.")
if not __debug__:
    parser.error("Enable Python assertions for geometry validation.")
dest.mkdir(exist_ok=True, parents=True)

# Include the basement in the survey, but leave its records untouched.
cells = [0x165A3, 0x80C6A, 0x165A7, 0x4A376]
w = F.Map()
w.read(data / "Skyrim.esm")
refs = {k: v for k, v in w.refs.items()
        if v.world == 0x1A26F or v.cell in cells or 'dragonsreach' in w.cells.get(v.cell, '').lower()}
w.refs = refs
paths = {r.base: 'meshes/' + w.meshes[r.base].replace('\\', '/') for r in refs.values() if r.base in w.meshes}
kits = (0x878C1, 0x87801, 0xD06CD, 0x73B89, 0x73B8A, 0x73BFF, 0x56ABC, 0x56ABB, 0x8FC41, 0x56ABD, 0x51925)
hits = {b: [q for glass, p, f in W.shapes(raw) if glass for q in F.planar_panels(p, f, 'wrwindows')]
        for b, raw in W.mesh_files(data, {b: paths[b] for b in kits})}


def vec(row, keys='xyz'):
    return np.array([float(row[i]) for i in keys])


def nearest(pt, surfaces):
    d, idx = min((np.linalg.norm(pt - o.center), i) for i, o in enumerate(surfaces))
    return d, surfaces[idx]


def texture_shapes(raw):
    """Follow the texture reference when several shapes share an arch shader."""
    parts = list(W.blocks(raw))
    tri = [(i, blk) for i, (tag, blk) in enumerate(parts) if tag == b'BSTriShape']
    for (i, blk), (_, ps, fs) in zip(tri, W.shapes(raw), strict=True):
        sh = W.unpack('<I', blk, 92 + 4 * W.unpack('<I', blk, 4)[0])[0]
        shader = parts[sh][1]
        tt = W.unpack('<I', shader, 40 + 4 * W.unpack('<I', shader, 8)[0])[0]
        assert parts[tt][0] == b'BSShaderTextureSet'
        p = parts[tt][1]
        tex = p[8:8 + W.unpack('<I', p, 4)[0]].decode('cp1252').lower().replace('/', '\\').split('\\')[-1]
        yield i, tex, ps, fs

def make_uplights():
    parts={}
    for b,raw in W.mesh_files(data,{b:paths[b] for b in (0x73C40,0x73C1A,0x73C17)}):
        pp=[]
        for i,tex,p,f in texture_shapes(raw):
            if tex!='wrwindows01.dds':continue
            for o in F.planar_panels(p,f,tex):
                if 47<o.w<49 and 39<o.h<40:
                    # these faces bound arches at sill +59..+98.61, apex +74.
                    pp.append(replace(o,center=o.center+[0.,0.,-o.h*.5-22.],h=74.))
        parts[b]=pp
    for fid,r in refs.items():
        if r.cell==0x165A7 and r.base in parts:
            for o in F.placed(parts[r.base],r):
                o.normal*=-1
                yield o



def fmt(value):return f"{value:.7f}"


def fmt9(value):return f"{value:.9f}"


def fid(value):return f"{value:08X}"


def read(key):
    return list(csv.DictReader(io.StringIO((base/(key+'.tsv')).read_text(encoding='utf-8-sig')),delimiter='\t'))


def write(file,rows,columns=None):
    with file.open('w',encoding='ascii',newline='') as f:
        out=csv.DictWriter(f,delimiter='\t',lineterminator='\n',fieldnames=columns or list(rows[0]))
        out.writeheader()
        out.writerows(rows)


def ident(row):return tuple(row[k] for k in ('cell','ref','x','y','z'))


def transom(q):
    # A glazed 24-unit strip crowns each of the two Kynareth doors.
    return q.ref.base in (0x73BFF, 0x51925) and 129 < q.w < 130 and 23 < q.h < 25


def extglass():
    for shell in (0x56ABF,0x56AC0,0x8FC42,0x56AC2,0x51926):
        r=refs[shell]
        sides=list(F.placed(hits[r.base],r))
        visited=set()
        for i,q in enumerate(sides):
            if i in visited or q.w<30 or (q.h<45 and not transom(q)):continue
            if 66<q.w<90 and q.h<180:
                idx=[j for j,v in enumerate(sides) if i!=j and abs(q.center[2]-v.center[2])<200 and np.linalg.norm((q.center-v.center)[:2])<1.2]
                assert len(idx)==1
                j=idx[0];v=sides[j]
                visited.add(j)
                direction=q.normal
                # The upper and lower texture islands form a single opening.
                zmin=min(q.center[2]-.5*q.h,v.center[2]-.5*v.h)
                zmax=max(q.center[2]+.5*q.h,v.center[2]+.5*v.h)
                p=(q.center if (q.center-v.center)@direction>0 else v.center).copy()
                p[2]=.5*(zmin+zmax)
                q=replace(q,center=p,h=zmax-zmin,w=min(q.w,v.w))
            yield q


def interior():
    for r in refs.values():
        if r.cell not in cells or r.base not in hits:continue
        for o in F.placed(hits[r.base],r):
            if (o.h>100 if r.cell!=0x165A7 else o.w>30 and o.h>60 or transom(o)):
                yield replace(o,normal=-o.normal)
    yield from make_uplights()
street=list(extglass())
inside=list(interior())


def local(o):
    sh=refs[0x51926] if o.ref.fid==0x51926 else refs[0x56AC0]
    return (o.center-sh.xyz)@F.rotation(*sh.angles)


def axis(o):
    sh=refs[0x51926] if o.ref.fid==0x51926 else refs[0x56AC0]
    return o.normal@F.rotation(*sh.angles)


def face(o):
    n=axis(o) if o.ref.world else o.normal
    return 'EW'[int(n[0]<0)] if abs(n[0])>.9 else 'NS'[int(n[1]<0)]


def xyz(o):
    return {k:fmt(v) for k,v in zip('x y z nx ny w h'.split(),(*o.center,*o.normal[:2],o.w,o.h))}


def geo():
    print('actual cells',Counter(hex(o.ref.cell) for o in inside),'street',Counter(fid(o.ref.fid) for o in street))
    for name,group in [('physical-street',street),('physical-room',inside)]:
        write(root/(name+'.tsv'),[dict(cell=fid(o.ref.cell),ref=fid(o.ref.fid),base=fid(o.ref.base),**xyz(o),side=face(o)) for o in group])

wins = [r for r in read('Windows') if int(r['cell'], 16) in cells]




def pairing():
    pairs={}
    def link(o,q):
        assert id(o) not in pairs
        pairs[id(o)]=(o,[q])
    def byFace(rooms,panes):
        arr=collections.defaultdict(list); ext=collections.defaultdict(list)
        for o in rooms:arr[face(o)].append(o)
        for q in panes:ext[face(q)].append(q)
        for axisName,g in arr.items():
            axisIndex=0 if axisName in 'NS' else 1
            grp=sorted(g,key=lambda o:o.center[axisIndex])
            out=sorted(ext[axisName],key=lambda o:local(o)[axisIndex])
            assert len(out)>=len(grp),(axisName,len(grp),len(out))
            if len(out)==len(grp):
                for p,q in zip(grp,out):link(p,q)
            elif len(out)==len(grp)+1 and len(grp)==4:
                # One fewer east window in the private quarters. The north end is shared.
                for p,q in zip(grp,out[:4]):link(p,q)
                pairs[id(grp[-1])][1].append(out[-1])
            elif len(out)==4 and len(grp)==2 and axisName=='N':
                # The east wing has two northward lights. The west wing has
                # the same pair outside, but no separate indoor wall.
                for j,p in enumerate(grp):
                    link(p,out[j+2])
                    pairs[id(p)][1].append(out[j])
            else:raise ValueError((axisName,len(grp),len(out)))
    hall=[o for o in inside if o.ref.cell==0x165A3]
    entrance=[q for q in street if q.ref.fid==0x56abf and q.h>100]
    byFace([o for o in hall if o.center[2]<0],entrance)
    byFace([o for o in hall if 0<o.center[2]<400],[q for q in street if q.ref.fid==0x56ac0 and local(q)[2]<0])
    byFace([o for o in hall if 400<o.center[2]],[q for q in street if q.ref.fid==0x56ac0 and local(q)[2]>0])
    for q in street:
        if q.ref.fid!=0x56abf or q.h>100:continue
        group=[o for o in hall if o.center[2]<0 and face(o)==face(q)]
        p=sorted(group,key=lambda o:o.center[1])[1]
        pairs[id(p)][1].append(q)
    jarl=[o for o in inside if o.ref.cell==0x80c6a]
    byFace(jarl,[q for q in street if q.ref.fid==0x8fc42])
    for axisName in 'NSWE':
        idx=0 if axisName in 'NS' else 1
        g=sorted([o for o in jarl if face(o)==axisName],key=lambda o:o.center[idx])
        out=sorted([q for q in street if q.ref.fid==0x56ac2 and face(q)==axisName],key=lambda q:local(q)[idx])
        assert len(out)==2
        for o,q in zip(g[(len(g)-2)//2:][:2],out):pairs[id(o)][1].append(q)
    # The two kits have equal counts on the ground floor. Preserve the
    # vetted 52 pairs and measure the upper gallery independently.
    temple=[o for o in inside if o.ref.cell==0x165A7]
    door,linked=refs[0x74EEB],refs[0x52756]
    rot=F.rotation(0,0,F.bearing(door,linked)[0])
    lower=[q for q in street if q.ref.fid==0x51926 and local(q)[2]<0]
    for o in temple:
        if transom(o):
            near = min((refs[k] for k in (0x74EEB, 0x166C7)), key=lambda t: np.linalg.norm(o.center - t.xyz))
            _, q = nearest(refs[near.link].xyz, [v for v in lower if transom(v)])
            assert np.linalg.norm(q.center[:2] - refs[near.link].xyz[:2]) < 6.
            link(o, q)
            continue
        if o.center[2]>400:continue
        raw=min([r for r in wins if r['ref']==fid(o.ref.fid)],key=lambda r:np.linalg.norm(vec(r)-o.center))
        d,q=nearest(vec(raw,'XYZ'),lower)
        assert d<1
        link(o,q)
    for roof in (False,True):
        g=[o for o in temple if o.center[2]>400 and bool(o.center[2]>800)==roof]
        out=[q for q in street if q.ref.fid==0x51926 and local(q)[2]>0 and bool(local(q)[2]>400)==roof]
        assert len(g)==len(out)
        def cost(o,q):
            expected=linked.xyz+rot@(o.center-door.xyz)*.75
            alignment=q.normal@(rot@o.normal)
            return np.linalg.norm(expected-q.center)**2+150000*(1-alignment)
        i,j=linear_sum_assignment(np.array([[cost(o,q) for q in out] for o in g]))
        for a,b in zip(i,j):
            o,q=g[a],out[b]
            link(o,q)

    assert len(pairs)==133
    assert len({id(q) for o,group in pairs.values() for q in group})==146
    return list(pairs.values())


def generate():
    tables={name:read(name) for name in ('Windows','Exterior','Shelter','Sun')}
    area={fid(x) for x in cells[:3]}
    sources=tables['Windows']
    changed=[];outside=[];aperture={}
    for o,group in pairing():
        cell=o.ref.cell
        temple=cell==0x165A7
        q=group[0]
        old=[r for r in sources if int(r['ref'],16)==o.ref.fid and np.linalg.norm(vec(r)-o.center)<8]
        assert len(old)<=1
        if old:row=old[0].copy()
        else:
            d={0x80c6a:0x9A15F,0x165A7:0x74EEB}[cell]
            if o.ref.fid == 0x73C00:
                d = 0x166C7
            row=dict(cell=fid(cell),door=fid(d),linked=fid(refs[d].link),ref=fid(o.ref.fid),base=fid(o.ref.base),editor=w.cells[cell])
            row.update(zip('ref_x ref_y ref_z ref_rx ref_ry ref_rz ref_scale'.split(),map(fmt9,(*o.ref.xyz,*o.ref.angles,o.ref.scale))))
            center=o.center-o.normal*1.15
            if temple and not transom(o):center[2]-=5
            row.update(zip('x y z nx ny'.split(),map(fmt,(*center,*o.normal[:2]))))
        row.update(status='candidate',material='diamond')
        width,height=(128.,22.) if transom(o) else (44.,60.) if temple else (o.w-.8,o.h-1.)
        row.update(w=fmt(width),h=fmt(height),scale=fmt(1. if transom(o) else 52./60. if temple else (q.h-2)/height))
        row.update(zip('X Y Z NX NY'.split(),map(fmt,(*q.center,*q.normal[:2]))))
        changed.append(row)
        aperture[ident(row)]=(q.center,q.normal,q.w,q.h,fid(q.ref.fid))
        for v in group:
            sh=v.ref
            surface=dict(zip('cell ref x y z'.split(),ident(row)),world=fid(sh.world),shell=fid(sh.fid),base=fid(sh.base),style='diamond',status='candidate',u0=fmt(0.),u1=fmt(1.),reason='open')
            width,height=(128.,22.) if transom(v) else (32.,52.) if temple else (v.w-1.6,v.h-2.)
            point=v.center.copy()
            if temple and not transom(v):point[2]-=4
            surface.update(zip('X Y Z NX NY W H bias'.split(),map(fmt,(*point,*v.normal[:2],width,height,0.9))))
            surface.update(zip('shell_x shell_y shell_z shell_rx shell_ry shell_rz shell_scale'.split(),map(fmt9,(*sh.xyz,*sh.angles,sh.scale))))
            outside.append(surface)
    def emit(key,rows):
        original=tables[key]
        same=[r for r in original if r['cell'] not in area]
        cols=list(original[0])
        write(root/(key+'-subset.tsv'),rows,cols)
        write(dest/(key+'.tsv'),same+rows,cols)
    emit('Windows',changed);emit('Exterior',outside)
    return tables,changed,outside,aperture,emit



def bake():
    raw,rows,streetrows,apert,emit=generate()
    exposure=[]; masks=[]; test=[]; camera=[]
    with tempfile.TemporaryDirectory(dir=root) as folder:
        b=rain.Buildings(data,Path(folder))
        b.fits={k:{'exteriorRef':v[-1]} for k,v in apert.items()}
        b.aperture=lambda row:apert[ident(row)]
        for cell in sorted(set(x['cell'] for x in rows)):
            bank=[x for x in rows if x['cell']==cell]
            print('at',cell,len(bank),flush=True)
            t=b.nearby(bank)
            lo,hi=t.min(axis=1),t.max(axis=1)
            scene,meshes,origin=sun.geometry(b,bank)
            for item in bank:
                key=ident(item)
                opening=apert[key]
                cover=rain.measure(t,lo,hi,opening)
                sunlight=sun.visibility(scene,origin,opening,'diamond')
                exposure.append(dict(zip(raw['Shelter'][0],(*key,*cover), strict=True)))
                masks.append(dict(zip(raw['Sun'][0],(*key,sunlight),strict=True)))
            for item in streetrows:
                if item['cell']!=cell: continue
                r=refs[int(item['shell'],16)]
                shell=b.local(w.meshes[r.base])[0]@F.rotation(*r.angles).T*r.scale+r.xyz
                p=vec(item,'XYZ')
                n=np.array([float(item['NX']),float(item['NY']),0.])
                width,height,bias=(float(item[k]) for k in ('W','H','bias'))
                access=ext.street_access(shell,p,n,width,height,bias)
                item['reason']=access
                distances=scene.run((p-origin+n*1.8)[None,:].astype(np.float32),n[None,:].astype(np.float32),query="DISTANCE")
                limit=min(float(distances[0])+1.8,640.)
                camera.append(dict(item,access=access,clear=fmt(limit),front=fmt(min(max(45.,height*.89),limit-16.))))
            del scene,meshes
        assert not b.missing
    print('shelter',Counter(x['cover'] for x in exposure))
    print('access',Counter(x['access'] for x in camera))
    print('short',Counter(x['shell'] for x in camera if float(x['clear'])<100))
    emit('Sun',masks);emit('Shelter',exposure)
    write(root/'approach.tsv',camera)

geo()
bake()

