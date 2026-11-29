#!/usr/bin/python3
import sys, pcbnew
from pcbnew import ToMM
import matplotlib; matplotlib.use('Agg')
import matplotlib.pyplot as plt
import gen_pcb as G
b = pcbnew.LoadBoard(sys.argv[1])
x0, y0, x1, y1 = [float(v) for v in sys.argv[3:7]] if len(sys.argv) > 6 else (-1, -1, G.W + 1, G.H + 1)
L = [(pcbnew.F_Cu, 'F'), (pcbnew.In2_Cu, 'In2'), (pcbnew.B_Cu, 'B')]
fig, axs = plt.subplots(1, 3, squeeze=True, figsize=(30, 10 * (y1 - y0) / (x1 - x0) + 0.6))
import zlib
def col(n): return plt.cm.tab20(zlib.crc32(n.encode()) % 20)
for ax, (lay, nm) in zip(axs, L):
    ax.plot(*zip(*(G.OUTLINE + G.OUTLINE[:1])), 'k-', lw=0.5)
    for fp in b.GetFootprints():
        for p in fp.Pads():
            if not p.IsOnLayer(lay): continue
            bb = p.GetBoundingBox(); n = p.GetNetname()
            ax.add_patch(plt.Rectangle((ToMM(bb.GetLeft()), ToMM(bb.GetTop())), ToMM(bb.GetWidth()), ToMM(bb.GetHeight()), color='#bbb' if n == 'GND' else ('#eee' if not n else col(n)), alpha=0.6))
            if n and n != 'GND' and x1 - x0 < 30: ax.text(ToMM(bb.GetCenter().x), ToMM(bb.GetCenter().y), fp.GetReference() + '.' + p.GetNumber() + '\n' + n, fontsize=5, ha='center', va='center', clip_on=True)
    for t in b.GetTracks():
        n = t.GetNetname()
        if t.GetClass() == 'PCB_VIA':
            ax.add_patch(plt.Circle((ToMM(t.GetPosition().x), ToMM(t.GetPosition().y)), 0.3, color='k' if n == 'GND' else col(n), fill=n != 'GND', lw=0.4))
        elif t.GetLayer() == lay:
            ax.plot([ToMM(t.GetStart().x), ToMM(t.GetEnd().x)], [ToMM(t.GetStart().y), ToMM(t.GetEnd().y)], '-', color='#777' if n == 'GND' else col(n), lw=ToMM(t.GetWidth()) * 72 * 27 / 3 / (x1 - x0) * 0.8, solid_capstyle='round')
    ax.set_xlim(x0, x1); ax.set_ylim(y1, y0); ax.set_aspect('equal'); ax.set_title(nm); ax.grid(lw=0.2)
plt.tight_layout(); plt.savefig(sys.argv[2], dpi=75)
