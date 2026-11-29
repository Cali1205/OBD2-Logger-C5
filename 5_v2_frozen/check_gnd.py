#!/usr/bin/python3
"""Independent raster check: is all GND copper (pours, tracks, pads, vias) one connected piece?"""
import sys, pcbnew, numpy as np
from pcbnew import ToMM
from PIL import Image, ImageDraw
from scipy import ndimage
S = 25  # px per mm
b = pcbnew.LoadBoard(sys.argv[1] if len(sys.argv) > 1 else 'obd2logger_v2.kicad_pcb')
LAY = (pcbnew.F_Cu, pcbnew.In1_Cu, pcbnew.In2_Cu, pcbnew.B_Cu)
imgs = {l: Image.new('1', (41 * S, 47 * S), 0) for l in LAY}
dr = {l: ImageDraw.Draw(i) for l, i in imgs.items()}
P = lambda v: (ToMM(v.x) * S, ToMM(v.y) * S)
for z in b.Zones():
    if z.GetIsRuleArea(): continue
    l = z.GetLayer(); ps = z.GetFilledPolysList(l)
    for i in range(ps.OutlineCount()):
        o = ps.Outline(i); dr[l].polygon([P(o.CPoint(k)) for k in range(o.PointCount())], fill=1)
        for h in range(ps.HoleCount(i)):
            ho = ps.Hole(i, h); dr[l].polygon([P(ho.CPoint(k)) for k in range(ho.PointCount())], fill=0)
links = []
for t in b.GetTracks():
    if t.GetNetname() != 'GND': continue
    if t.GetClass() == 'PCB_VIA':
        x, y = P(t.GetPosition()); r = ToMM(t.GetWidth()) / 2 * S
        for l in dr: dr[l].ellipse([x - r, y - r, x + r, y + r], fill=1)
        links.append((x, y))
    else:
        w = ToMM(t.GetWidth()) * S; x1, y1 = P(t.GetStart()); x2, y2 = P(t.GetEnd())
        d = dr[t.GetLayer()]; d.line([x1, y1, x2, y2], fill=1, width=int(round(w)))
        for (x, y) in ((x1, y1), (x2, y2)): d.ellipse([x - w / 2, y - w / 2, x + w / 2, y + w / 2], fill=1)
pads = []
for fp in b.GetFootprints():
    for p in fp.Pads():
        if p.GetNetname() != 'GND': continue
        bb = p.GetBoundingBox(); r = [ToMM(bb.GetLeft()) * S, ToMM(bb.GetTop()) * S, ToMM(bb.GetRight()) * S, ToMM(bb.GetBottom()) * S]
        for l in dr:
            if p.IsOnLayer(l): dr[l].rectangle(r, fill=1); pads.append((fp.GetReference() + '-' + p.GetNumber(), l, P(p.GetPosition())))
        if p.GetAttribute() == pcbnew.PAD_ATTRIB_PTH: links.append(P(p.GetPosition()))
lab = {}; off = 0; parent = {}
def find(a):
    parent.setdefault(a, a)
    while parent[a] != a: a = parent[a]
    return a
for l, im in imgs.items():
    la, n = ndimage.label(np.array(im)); lab[l] = np.where(la > 0, la + off, 0); off += n
for (x, y) in links:
    ids = [int(lab[l][int(y), int(x)]) for l in LAY]; ids = [i for i in ids if i]
    for i in ids[1:]: parent[find(i)] = find(ids[0])
groups = {}
for name, l, (x, y) in pads: groups.setdefault(find(int(lab[l][int(y), int(x)])), []).append(name)
print('GND pad groups:', len(groups))
for k, v in sorted(groups.items(), key=lambda kv: -len(kv[1])): print('  ', len(v), sorted(set(v))[:12])
# copper pieces without any pad
allc = set(find(int(v)) for l in lab for v in np.unique(lab[l]) if v)
orph = allc - set(groups)
for o in orph:
    for l in lab:
        m = np.isin(lab[l], [v for v in np.unique(lab[l]) if v and find(int(v)) == o])
        if m.any():
            ys, xs = np.nonzero(m); print('  pad-less GND copper on', b.GetLayerName(l), 'area %.2f mm2' % (m.sum() / S / S), 'bbox', [round(v / S, 1) for v in (xs.min(), ys.min(), xs.max(), ys.max())])
