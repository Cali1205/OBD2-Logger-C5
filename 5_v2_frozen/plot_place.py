#!/usr/bin/python3
"""placement picture (pads coloured by net class, courtyards) + courtyard overlap report"""
import sys, pcbnew, itertools
from pcbnew import ToMM
import matplotlib; matplotlib.use('Agg')
import matplotlib.pyplot as plt
import gen_pcb as G
b = pcbnew.LoadBoard(sys.argv[1])
fig, axs = plt.subplots(1, 2, figsize=(20, 11.5))
boxes = {'F': [], 'B': []}
for side, ax, lay in (('F', axs[0], pcbnew.F_Cu), ('B', axs[1], pcbnew.B_Cu)):
    ax.plot(*zip(*(G.OUTLINE + G.OUTLINE[:1])), 'k-')
    for fp in b.GetFootprints():
        ref = fp.GetReference(); pads = [p for p in fp.Pads() if p.IsOnLayer(lay)]
        if not pads: continue
        for p in pads:
            bb = p.GetBoundingBox(); n = p.GetNetname()
            col = '#888' if n == 'GND' else ('#d33' if n in G.POWER else ('#fa0' if n in G.RF else ('#ccc' if not n else '#38c')))
            ax.add_patch(plt.Rectangle((ToMM(bb.GetLeft()), ToMM(bb.GetTop())), ToMM(bb.GetWidth()), ToMM(bb.GetHeight()), color=col))
            if ref in ('U4',) or len(pads) <= 20:
                ax.text(ToMM(bb.GetCenter().x), ToMM(bb.GetCenter().y), p.GetNumber(), fontsize=4, ha='center', va='center')
        if ref in ('M1', 'J1'): continue
        cb = fp.GetBoundingBox(False, False)
        r = (ToMM(cb.GetLeft()), ToMM(cb.GetTop()), ToMM(cb.GetRight()), ToMM(cb.GetBottom()))
        boxes[side].append((ref, r))
        ax.add_patch(plt.Rectangle((r[0], r[1]), r[2] - r[0], r[3] - r[1], fill=False, ec='g', lw=0.5))
        ax.text((r[0] + r[2]) / 2, r[1] + 0.1, ref, fontsize=6, color='g', ha='center', va='top')
    ax.set_xlim(-1, G.W + 1); ax.set_ylim(G.H + 1, -1); ax.set_aspect('equal'); ax.set_title(side); ax.grid(lw=0.2)
    ax.set_xticks(range(0, 41, 2)); ax.set_yticks(range(0, 47, 2))
    if side == 'B': ax.add_patch(plt.Rectangle((12, 21), 28, 18, fill=False, ec='m', lw=1))
plt.tight_layout(); plt.savefig(sys.argv[2], dpi=110)
for side in boxes:
    for (a, ra), (c, rc) in itertools.combinations(boxes[side], 2):
        ox = min(ra[2], rc[2]) - max(ra[0], rc[0]); oy = min(ra[3], rc[3]) - max(ra[1], rc[1])
        if ox > 0.05 and oy > 0.05: print('overlap %s %s/%s %.2f x %.2f' % (side, a, c, ox, oy))
    for ref, r in boxes[side]:
        if r[0] < 0.2 or r[1] < 0.2 or r[2] > G.W - 0.2 or r[3] > G.H - 0.2 or (r[0] < G.NOTCH_X + 0.2 and r[3] > G.BAR - 0.2 and r[1] > G.BAR - 3 and r[0] < G.NOTCH_X - 1):
            print('edge', side, ref, [round(v, 2) for v in r])
