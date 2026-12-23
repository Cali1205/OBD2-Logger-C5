"""Small 2-layer grid maze router (A*, 0.1 mm grid) + GND/power pours for the v1.1 board (KiCad 10 port of 1_pcb_v1).
Builds the placement with gen_pcb.py, writes the routed board.  DRC: see make_outputs.py.
Usage: route_pcb.py [number of net orderings to try] [use exactly this ordering]
"""
import sys, os, heapq, math
sys.path.append(os.environ.get('PCB_PYLIB', ''))   # folder with numpy + scipy, KiCad's Python ignores PYTHONPATH
import numpy as np
from scipy import ndimage
import pcbnew
from pcbnew import FromMM, ToMM, VECTOR2I
import gen_pcb as G

NAME = G.NAME
g = 0.1                                   # grid pitch, mm
NX, NY = int(round(G.W / g)) + 1, int(round(G.H / g)) + 1
CLR = 0.16                                # routing clearance (JLCPCB minimum is 0.127)
EDGE = 0.35                               # copper to board edge
W_SIG = 0.2
VIA_D, VIA_DRILL = 0.6, 0.3
ORDER = ['VIN', 'VBAT', 'VBAT_F', '+5V', 'VBUS', 'SD_VDD', '+3V3', 'CANH', 'CANL', 'SD_GATE', 'SD_DAT1', 'SD_DAT2',
                 'SD_CLK', 'SD_MOSI', 'SD_MISO', 'SD_CS', 'CAN_RX', 'CAN_TX', 'CAN_STB', 'VBAT_SENSE', 'SD_EN']

def disc(r_mm):
    R = int(math.ceil(r_mm / g - 1e-9))
    yy, xx = np.mgrid[-R:R + 1, -R:R + 1]
    return (xx * xx + yy * yy) * g * g <= r_mm * r_mm + 1e-9

def rect_cells(x0, y0, x1, y1):
    """inclusive index ranges of grid points inside the rectangle"""
    ix0, ix1 = int(math.ceil(x0 / g - 1e-6)), int(math.floor(x1 / g + 1e-6))
    iy0, iy1 = int(math.ceil(y0 / g - 1e-6)), int(math.floor(y1 / g + 1e-6))
    return max(ix0, 0), max(iy0, 0), min(ix1, NX - 1), min(iy1, NY - 1)

class Router:
    def __init__(self, pads):
        self.pads = pads
        self.trk = {}; self.vias = []; self.segs = []
        self.hist = np.zeros((2, NY, NX)); self.soft = None; self.cache = {}      # congestion history / extra cost while ripping up
        self.inside_rects = [(0, 0, G.W, G.BAR), (G.NOTCH_X, 0, G.W, G.H)]

        self.fix = {}; self.fix_vias = []; self.fix_segs = []; self.fix_parts = []         # hand-laid copper, never ripped up
        for net, w, kind, pts in G.FIXED:
            cells = [(int(round(y / g)), int(round(x / g))) for x, y in pts]
            part = np.zeros((2, NY, NX), bool)
            if kind == 'V':
                self.fix_vias += [(x, y, net) for y, x in cells]
                for y, x in cells:
                    one = np.zeros((2, NY, NX), bool); one[:, y, x] = True; self.fix_parts.append((net, one))
                continue
            l = 'FB'.index(kind); grid = self.fix.setdefault((l, net, w / 2), np.zeros((NY, NX), bool))
            for (y1, x1), (y2, x2) in zip(cells, cells[1:]):
                n = max(abs(y2 - y1), abs(x2 - x1)); assert n and (y1 == y2 or x1 == x2 or abs(y2 - y1) == abs(x2 - x1)), (net, pts)
                for k in range(n + 1): part[l, y1 + (y2 - y1) * k // n, x1 + (x2 - x1) * k // n] = True
            grid |= part[l]; self.fix_parts.append((net, part)); self.fix_segs.append((l, net, w, [(x * g, y * g) for y, x in cells]))

    @staticmethod
    def read_pads(board):
        pads = []
        for fp in board.GetFootprints():
            for p in fp.Pads():
                bb = p.GetBoundingBox()
                r = (ToMM(bb.GetLeft()), ToMM(bb.GetTop()), ToMM(bb.GetRight()), ToMM(bb.GetBottom()))
                tht = p.GetAttribute() == pcbnew.PAD_ATTRIB_PTH
                layers = [0, 1] if tht else ([0] if p.IsOnLayer(pcbnew.F_Cu) else [1])
                pads.append(dict(net=p.GetNetname(), layers=layers, rect=r, smd=not tht,
                                 ref=fp.GetReference() + '-' + p.GetNumber()))
        pads.sort(key=lambda p: (p['ref'], p['rect']))
        return pads

    def allowed(self, margin):
        a = np.zeros((NY, NX), bool)
        for (x0, y0, x1, y1) in self.inside_rects:
            ix0, iy0, ix1, iy1 = rect_cells(x0 + margin, y0 + margin, x1 - margin, y1 - margin)
            a[iy0:iy1 + 1, ix0:ix1 + 1] = True
        return a

    def near(self, grid):
        """distance (mm) of every cell to the copper centre lines in grid, cached until the grid changes"""
        k = id(grid); n = int(np.count_nonzero(grid))
        if self.cache.get(k, (None, None))[:2] != (n, grid.tobytes() if n else b''):
            self.cache[k] = (n, grid.tobytes() if n else b'', ndimage.distance_transform_edt(~grid) * g if n else np.full(grid.shape, 1e9))
        return self.cache[k][2]

    def near_vias(self, net, fixed):
        pts = tuple(sorted((x, y) for x, y, n in (self.fix_vias if fixed else self.vias) if n == net)); k = ('v', pts)
        if k not in self.cache:
            m = np.ones((NY, NX), bool)
            for x, y in pts: m[y, x] = False
            self.cache[k] = ndimage.distance_transform_edt(m) * g
        return self.cache[k]

    def blocked(self, net, r_own, only=None):
        """cells where the centre of a round object of radius r_own (net `net`) may NOT be; only = consider only these other nets' copper"""
        out = np.zeros((2, NY, NX), bool)
        for l in (0, 1):
            m = ~self.allowed(EDGE + r_own)
            for lay, rc in G.KEEPOUT:
                if lay == 'FB'[l] and net != 'GND':
                    ix0, iy0, ix1, iy1 = rect_cells(*rc); m[iy0:iy1 + 1, ix0:ix1 + 1] = True
            for x0, y0, x1, y1 in ([G.J2_VOID] if l == 0 else []) + [rc for lay, rc in G.TAIL_VOID if lay == 'FB'[l] and net == 'GND']:
                d = r_own + 0.05
                ix0, iy0, ix1, iy1 = rect_cells(x0 - d, y0 - d, x1 + d, y1 + d); m[iy0:iy1 + 1, ix0:ix1 + 1] = True
            for p in self.pads:
                if l in p['layers'] and p['net'] != net:
                    x0, y0, x1, y1 = p['rect']; d = r_own + CLR
                    ix0, iy0, ix1, iy1 = rect_cells(x0 - d, y0 - d, x1 + d, y1 + d)
                    m[iy0:iy1 + 1, ix0:ix1 + 1] = True
            for (tl, tnet, hw), grid in [*self.fix.items(), *((k, v) for k, v in self.trk.items() if only is None or k[1] in only)]:
                if tl == l and tnet != net: m |= self.near(grid) <= hw + CLR + r_own + 0.03
            for fixed, vias in ((True, self.fix_vias), (False, self.vias)):
                for vnet in {v[2] for v in vias} - {net}:
                    if fixed or only is None or vnet in only: m |= self.near_vias(vnet, fixed) <= VIA_D / 2 + CLR + r_own + 0.03
            out[l] = m
        return out

    def via_ok_map(self, net, only=None):
        bl = self.blocked(net, VIA_D / 2, only)
        ok = ~(bl[0] | bl[1])
        for p in self.pads:                       # no via in / next to any SMD pad, no via in own THT pad
            if net == 'GND' and p['net'] == 'GND' and p['ref'].startswith('J1-'): continue   # stitching in the big GND solder pads is fine
            x0, y0, x1, y1 = p['rect']; d = VIA_D / 2 + (0.1 if p['smd'] else 0.0)
            ix0, iy0, ix1, iy1 = rect_cells(x0 - d, y0 - d, x1 + d, y1 + d)
            ok[iy0:iy1 + 1, ix0:ix1 + 1] = False
        vg = np.zeros((NY, NX), bool)
        for (ix, iy, vnet) in self.fix_vias + self.vias:
            if only is None or vnet in only or vnet == net or (ix, iy, vnet) in self.fix_vias: vg[iy, ix] = True
        if vg.any(): ok &= ~ndimage.binary_dilation(vg, structure=disc(VIA_D + 0.25))   # hole-to-hole
        return ok

    def pad_cells(self, p, shrink):
        x0, y0, x1, y1 = p['rect']
        sx = min(shrink, (x1 - x0) / 2 - 0.051); sy = min(shrink, (y1 - y0) / 2 - 0.051)
        if not p['smd']: sy = max(sy, 0.75)       # stay inside the oval of the offset THT pads
        return rect_cells(x0 + sx, y0 + sy, x1 - sx, y1 - sy)

    def route_net(self, net, width, fcost=1.0, bcost=1.5, via_cost=14.0):
        """Kruskal-style: every pad starts as its own component; components are joined one by one."""
        self.cost = (fcost, bcost, via_cost); self.ripped = set()
        pads = [p for p in self.pads if p['net'] == net]
        if len(pads) < 2: return 0
        hw = width / 2
        bl = {width: self.blocked(net, hw)}
        comps = []; thin = []
        for p in pads:
            c = np.zeros((2, NY, NX), bool)
            ix0, iy0, ix1, iy1 = self.pad_cells(p, min(hw, W_SIG / 2) if p['smd'] else hw)
            for l in p['layers']: c[l, iy0:iy1 + 1, ix0:ix1 + 1] = True
            comps.append(c)
            if p['ref'] in G.THIN: thin.append(c)
        for part in [p for n, p in self.fix_parts if n == net]:          # merge what the hand-laid copper already joins
            hit = [c for c in comps if (c & part).any()]
            comps = [c for c in comps if not (c & part).any()] + [np.logical_or.reduce([part, *hit])]
        fails = 0; dead = []
        while len(comps) > 1:
            # pick the pair of components that are closest to each other
            best = None
            for i, c in enumerate(comps):
                others = np.zeros((2, NY, NX), bool)
                for j, o in enumerate(comps):
                    if j != i: others |= o
                d = ndimage.distance_transform_edt(~(others[0] | others[1]))
                dm = d[c[0] | c[1]].min()
                if best is None or dm < best[0]: best = (dm, i, others, d)
            _, i, others, d = best
            via_ok = self.via_ok_map(net)
            for wd in [W_SIG] if any(comps[i] is c for c in thin) else [width] + [w for w in (0.4, 0.3, W_SIG) if w < width]:
                if wd not in bl: bl[wd] = self.blocked(net, wd / 2)
                res = self.astar(comps[i], others, d, bl[wd], via_ok)
                if res is not None: break
            if res is None:                       # push through other nets, rip those up; the caller re-routes them
                wd = min(width, 0.3); others_n = {k[1] for k in self.trk} - {net, 'GND'}
                occ = {n: self.blocked(net, wd / 2, {n}) for n in others_n}
                pad_bl = self.blocked(net, wd / 2, {'GND'})
                self.soft = np.where(sum((o & ~pad_bl).astype(float) for o in occ.values()) > 0, 4.0 + self.hist, 0.0)
                res = self.astar(comps[i], others, d, pad_bl, self.via_ok_map(net, {'GND'})); self.soft = None
                if res is not None:
                    vm = [(p[1], p[2]) for p, n in zip(res, res[1:]) if p[0] != n[0]]
                    base = self.blocked(net, VIA_D / 2, set()) if vm else None
                    for n in others_n:
                        vb = self.blocked(net, VIA_D / 2, {n}) & ~base if vm else None
                        if any(occ[n][p] for p in res if not pad_bl[p]) or any(vb[l][p] for p in vm for l in (0, 1)): self.ripped.add(n)
                    for p in res: self.hist[p[0], max(p[1] - 3, 0):p[1] + 4, max(p[2] - 3, 0):p[2] + 4] += 3.0
                    for n in self.ripped: self.rip(n)
            if res is None:
                fails += 1; dead.append(comps.pop(i)); continue
            path = res
            self.commit(net, wd, path, comps[i])
            end = path[-1]
            j = next(k for k, o in enumerate(comps) if k != i and o[end])
            comps[j] |= comps[i]; comps.pop(i)
        return fails

    def rip(self, net):
        self.trk = {k: v for k, v in self.trk.items() if k[1] != net}
        self.segs = [s for s in self.segs if s[1] != net]; self.vias = [v for v in self.vias if v[2] != net]

    def fanout(self, net, width):
        """give every SMD pad of `net` on F its own via (plane connection) before the board fills up"""
        self.cost = (1.0, 1.0, 1e9); hw = width / 2; n = 0
        bl = self.blocked(net, hw)
        for p in [p for p in self.pads if p['net'] == net and p['smd'] and p['layers'] == [0] and not p['ref'].startswith('U1-9')]:
            via_ok = self.via_ok_map(net) & ~bl[0] & ~bl[1]
            c = np.zeros((2, NY, NX), bool)
            ix0, iy0, ix1, iy1 = self.pad_cells(p, W_SIG / 2)
            c[0, iy0:iy1 + 1, ix0:ix1 + 1] = True
            if any(n == net and (c & q).any() for n, q in self.fix_parts): continue
            tgt = np.zeros((2, NY, NX), bool); tgt[0] = via_ok
            d = ndimage.distance_transform_edt(~via_ok)
            if d[c[0]].min() > 30: continue                      # nothing within 3 mm: leave it to the pour
            path = self.astar(c, tgt, d, bl, np.zeros((NY, NX), bool))
            if path is None: continue
            self.commit(net, width, path, c)
            self.vias.append((path[-1][2], path[-1][1], net)); n += 1
        return n

    def astar(self, src, tgt, dist, bl, via_ok):
        """src/tgt: bool (2,NY,NX); dist: 2-D euclidean distance (cells) to the target, used as heuristic"""
        N = NY * NX; src = src.ravel(); goal = tgt.ravel().tolist(); shut = (bl & ~tgt).ravel().tolist(); wall = bl.ravel().tolist()
        h = dist.ravel().tolist() * 2; via = via_ok.ravel().tolist(); soft = None if self.soft is None else self.soft.ravel().tolist()
        gs = [1e18] * (2 * N); prev = {}; pq = []
        s3 = src.reshape(2, NY, NX); rim = src & ~np.stack([ndimage.binary_erosion(s3[0]), ndimage.binary_erosion(s3[1])]).ravel()
        for a in np.flatnonzero(src).tolist(): gs[a] = 0.0
        for a in np.flatnonzero(rim).tolist(): pq.append((h[a], 0.0, a, -1))       # seed only the rim of the source
        heapq.heapify(pq); push, pop = heapq.heappush, heapq.heappop
        moves = [(1, 0, 1.0), (-1, 0, 1.0), (0, 1, 1.0), (0, -1, 1.0), (1, 1, 1.4142), (1, -1, 1.4142), (-1, 1, 1.4142), (-1, -1, 1.4142)]
        steps = [[(i, dx + dy * NX, dx if dy else 0, dy * NX if dx else 0, c * lc) for i, (dx, dy, c) in enumerate(moves)] for lc in self.cost[:2]]
        TURN = 0.4; VIA_COST = self.cost[2]          # every wall cell lies inside the board edge margin, so no index can leave the grid
        while pq:
            f, gc, a, d = pop(pq)
            if gc > gs[a] + 1e-9: continue
            if goal[a]:
                path = [a]
                while a in prev: a = prev[a]; path.append(a)
                return [(a // N, a % N // NX, a % N % NX) for a in path[::-1]]
            for i, da, dx, dy, c in steps[a // N]:
                b = a + da
                if shut[b] or (dx and (wall[a + dx] or wall[a + dy])): continue
                ng = gc + c + (TURN if d != i and d != -1 else 0.0) + (soft[b] if soft else 0.0)
                if ng < gs[b] - 1e-9: gs[b] = ng; prev[b] = a; push(pq, (ng + h[b], ng, b, i))
            b = a - N if a >= N else a + N
            if via[a % N] and not wall[b] and gc + VIA_COST < gs[b] - 1e-9:
                gs[b] = gc + VIA_COST; prev[b] = a; push(pq, (gs[b] + h[b], gs[b], b, -1))
        return None

    def commit(self, net, width, path, comp):
        tree = comp
        hw = width / 2
        run = [path[0]]
        def flush(run):
            if len(run) < 2: return
            l = run[0][0]
            key = (l, net, hw)
            grid = self.trk.setdefault(key, np.zeros((NY, NX), bool))
            pts = []
            for (_, y, x) in run:
                grid[y, x] = True; tree[l, y, x] = True
            # collinear compression
            pts = [run[0]]
            for a, bb, c in zip(run, run[1:], run[2:]):
                if (bb[1] - a[1], bb[2] - a[2]) != (c[1] - bb[1], c[2] - bb[2]): pts.append(bb)
            pts.append(run[-1])
            self.segs.append((l, net, width, [(p[2] * g, p[1] * g) for p in pts]))
        for a, bb in zip(path, path[1:]):
            if a[0] != bb[0]:
                flush(run); self.vias.append((a[2], a[1], net))
                tree[0, a[1], a[2]] = tree[1, a[1], a[2]] = True
                run = [bb]
            else:
                run.append(bb)
        flush(run)

def stitch(r, step=3.0, limit=150):
    """GND stitching vias so that the F and B pours become one net-wide plane"""
    ok = r.via_ok_map('GND'); n = 0
    k = int(round(step / g))
    for iy in range(k // 2, NY, k):
        for ix in range(k // 2, NX, k):
            # search the neighbourhood of the lattice point for a legal spot
            best = None
            for dy in range(-k // 3, k // 3 + 1, 2):
                for dx in range(-k // 3, k // 3 + 1, 2):
                    y, x = iy + dy, ix + dx
                    if 0 <= y < NY and 0 <= x < NX and ok[y, x]:
                        d = abs(dx) + abs(dy)
                        if best is None or d < best[0]: best = (d, y, x)
            if best and n < limit:
                _, y, x = best
                r.vias.append((x, y, 'GND')); n += 1
                yy, xx = np.ogrid[:NY, :NX]
                ok &= ((xx - x) ** 2 + (yy - y) ** 2) * g * g > (VIA_D + 0.3) ** 2
    return n

STITCH = set()

def write_routes(b, segs, vias):
    nets = b.GetNetsByName()
    for (l, net, w, pts) in segs:
        for (x1, y1), (x2, y2) in zip(pts, pts[1:]):
            t = pcbnew.PCB_TRACK(b); t.SetStart(G.mm(x1, y1)); t.SetEnd(G.mm(x2, y2))
            t.SetWidth(FromMM(w)); t.SetLayer(pcbnew.F_Cu if l == 0 else pcbnew.B_Cu)
            t.SetNet(nets[net]); b.Add(t)
    for (ix, iy, net) in vias:
        if net == 'GND*': STITCH.add((ix, iy)); net = 'GND'
        v = pcbnew.PCB_VIA(b); v.SetPosition(G.mm(ix * g, iy * g)); v.SetWidth(FromMM(VIA_D)); v.SetDrill(FromMM(VIA_DRILL))
        v.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu); v.SetNet(nets[net]); b.Add(v)

def attempt(args):
    pads, seed = args
    import random
    rnd = random.Random(seed)
    sig = list(ORDER)
    if seed: rnd.shuffle(sig)
    r = Router(pads); fails = {}
    r.fanout('GND', 0.3)
    queue = sig; budget = 200
    while queue and budget:
        net = queue.pop(0); budget -= 1
        r.rip(net); f = r.route_net(net, G.WIDTH.get(net, W_SIG))
        if f: fails[net] = f
        else: fails.pop(net, None)
        queue += [n for n in sorted(r.ripped) if n not in queue]
    for n in queue: fails[n] = 1
    r.segs += r.fix_segs; r.vias += r.fix_vias; r.fix_vias = []
    n_routed = len(r.vias); stitch(r)
    ok = r.via_ok_map('GND')
    r.vias = [(x, y, n) for (x, y, n) in r.vias[:n_routed]] + [(x, y, 'GND*') for (x, y, n) in r.vias[n_routed:]]
    cut = sum(math.dist(a, c) for s in r.segs if s[0] == 1 and s[1] != 'GND' for a, c in zip(s[3], s[3][1:]))      # tracks cut the GND plane on B
    score = round(1000 * sum(fails.values()) + cut)
    return score, seed, fails, r.segs, r.vias, ok

def add_zones(b):
    nets = b.GetNetsByName()
    for prio, (net, lay, poly) in enumerate([('GND', pcbnew.F_Cu, G.OUTLINE), ('GND', pcbnew.B_Cu, G.OUTLINE)]
                                            + [(n, pcbnew.F_Cu, p) for n, p in G.POURS.items()]):
        z = pcbnew.ZONE(b); z.SetLayer(lay); z.SetNet(nets[net])
        ol = z.Outline(); ol.NewOutline()
        for (x, y) in poly: ol.Append(FromMM(x), FromMM(y))
        z.SetLocalClearance(FromMM(0.2)); z.SetMinThickness(FromMM(0.2))
        z.SetPadConnection(pcbnew.ZONE_CONNECTION_THERMAL if net == 'GND' else pcbnew.ZONE_CONNECTION_FULL)
        z.SetThermalReliefGap(FromMM(0.25)); z.SetThermalReliefSpokeWidth(FromMM(0.4))
        z.SetIslandRemovalMode(pcbnew.ISLAND_REMOVAL_MODE_ALWAYS)
        z.SetAssignedPriority(prio); b.Add(z)
    pcbnew.ZONE_FILLER(b).Fill(b.Zones())

def trim_stubs(b):
    """The router may join a hand-laid track in its middle: cut the end that then leads nowhere."""
    tr = [t for t in b.GetTracks() if t.GetNetname() != 'GND']
    pads = [p for fp in b.GetFootprints() for p in fp.Pads()]
    for t in tr:
        if t.GetClass() == 'PCB_VIA' or t.GetNetname() in G.POURS: continue
        same = [o for o in tr if o is not t and o.GetNetname() == t.GetNetname() and o.IsOnLayer(t.GetLayer())]
        ends = [e for o in same for e in (o.GetStart(), o.GetEnd())]
        for end, put in ((t.GetStart(), t.SetStart), (t.GetEnd(), t.SetEnd)):
            if any(o.HitTest(end) for o in same) or any(p.IsOnLayer(t.GetLayer()) and p.HitTest(end) for p in pads): continue
            on = [e for e in ends if t.HitTest(e)]
            if on: put(min(on, key=lambda e: (e - end).EuclideanNorm()))

if __name__ == '__main__':
    from multiprocessing import Pool
    G.write_project(NAME + '.kicad_pro')
    pcbnew.SaveBoard(NAME + '.kicad_pcb', G.build())      # always start from the unrouted placement
    b = pcbnew.LoadBoard(NAME + '.kicad_pcb')
    pads = Router.read_pads(b)
    seeds = [int(sys.argv[2])] if len(sys.argv) > 2 else range(int(sys.argv[1]) if len(sys.argv) > 1 else 12)
    with Pool(min(len(seeds), 12)) as pool:
        res = []
        for x in pool.imap_unordered(attempt, [(pads, s) for s in seeds]):
            res.append(x)
            if sum(not y[2] for y in res) == 3: break          # three complete routings are enough to choose from
    for r in sorted(res, key=lambda r: r[0]): print('seed %2d score %5d fails %s  vias %d' % (r[1], r[0], r[2], len(r[4])))
    score, seed, fails, segs, vias, gnd_ok = min(res, key=lambda r: (r[0], len(r[4])))
    write_routes(b, segs, vias)
    trim_stubs(b)
    add_zones(b)
    # tie every pour island to the opposite plane (uses the real filled polygons)
    for it in range(3):
        zones = {z.GetLayer(): z for z in b.Zones() if z.GetNetname() == 'GND'}
        polys = {l: z.GetFilledPolysList(l) for l, z in zones.items()}
        def inside(ps, x, y, idx=-1):
            return all(ps.Contains(VECTOR2I(FromMM(x + dx), FromMM(y + dy)), idx) for dx, dy in ((0, 0), (.42, 0), (-.42, 0), (0, .42), (0, -.42)))
        added = []
        for l, ps in polys.items():
            other = polys[pcbnew.B_Cu if l == pcbnew.F_Cu else pcbnew.F_Cu]
            if ps.OutlineCount() < 2: continue
            for idx in range(ps.OutlineCount()):
                if any(ps.Contains(G.mm(ix * g, iy * g), idx) for (ix, iy, n) in vias if n.startswith('GND')): continue
                bb = ps.Outline(idx).BBox()
                x0, y0, x1, y1 = (int(ToMM(v) / g) for v in (bb.GetLeft(), bb.GetTop(), bb.GetRight(), bb.GetBottom()))
                done = False
                for iy in range(max(y0, 0), min(y1, NY - 1) + 1, 2):
                    for ix in range(max(x0, 0), min(x1, NX - 1) + 1, 2):
                        if gnd_ok[iy, ix] and inside(ps, ix * g, iy * g, idx) and inside(other, ix * g, iy * g):
                            added.append((ix, iy, 'GND*')); done = True
                            yy, xx = np.ogrid[:NY, :NX]
                            gnd_ok &= ((xx - ix) ** 2 + (yy - iy) ** 2) * g * g > (VIA_D + 0.3) ** 2
                            break
                    if done: break
        if not added: break
        write_routes(b, [], added); vias = vias + added
        pcbnew.ZONE_FILLER(b).Fill(b.Zones())
        print('island stitching pass', it, '+%d vias' % len(added))
    # drop stitching vias that only join two orphan islands (islands without any pad vanish on refill)
    zones = {z.GetLayer(): z for z in b.Zones() if z.GetNetname() == 'GND'}
    polys = {l: z.GetFilledPolysList(l) for l, z in zones.items()}
    def node(l, pos):
        ps = polys[l]
        for idx in range(ps.OutlineCount()):
            if ps.Contains(pos, idx): return (l, idx)
        return None
    parent = {}
    def find(a):
        parent.setdefault(a, a)
        while parent[a] != a: a = parent[a]
        return a
    gvias = [t for t in b.GetTracks() if t.GetClass() == 'PCB_VIA' and t.GetNetname() == 'GND']
    for v in gvias:
        a, c = node(pcbnew.F_Cu, v.GetPosition()), node(pcbnew.B_Cu, v.GetPosition())
        if a and c: parent[find(a)] = find(c)
    c5 = [p for fp in b.GetFootprints() if fp.GetReference() == 'C5' for p in fp.Pads() if p.GetNetname() == 'GND'][0]
    main = find(node(pcbnew.F_Cu, c5.GetPosition()))
    nrm = 0
    for v in gvias:
        a, c = node(pcbnew.F_Cu, v.GetPosition()), node(pcbnew.B_Cu, v.GetPosition())
        key = (int(round(ToMM(v.GetPosition().x) / g)), int(round(ToMM(v.GetPosition().y) / g)))
        if key in STITCH and not ((a and find(a) == main) or (c and find(c) == main)):
            b.Remove(v); nrm += 1
    if nrm:
        pcbnew.ZONE_FILLER(b).Fill(b.Zones()); print('removed', nrm, 'orphan stitching vias')
    b.BuildConnectivity()
    pcbnew.SaveBoard(NAME + '.kicad_pcb', b)
    G.write_project(NAME + '.kicad_pro')                  # SaveBoard rewrites it without the net classes
    print('chosen seed', seed, 'failures:', fails)
