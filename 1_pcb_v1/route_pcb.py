#!/usr/bin/python3
"""Small 2-layer grid maze router (A*, 0.1 mm grid) + GND pours + DRC for the OBD2 logger board.
Reads obd2logger.kicad_pcb (placement, from gen_pcb.py), writes the routed board back.
"""
import sys, heapq, math
import numpy as np
from scipy import ndimage
import pcbnew
from pcbnew import FromMM, ToMM, VECTOR2I
import gen_pcb as G

NAME = sys.argv[1] if len(sys.argv) > 1 else 'obd2logger'
g = 0.1                                   # grid pitch, mm
NX, NY = int(round(G.W / g)) + 1, int(round(G.H / g)) + 1
CLR = 0.16                                # routing clearance (JLCPCB minimum is 0.127)
EDGE = 0.35                               # copper to board edge
W_SIG, W_PWR = 0.2, 0.4
VIA_D, VIA_DRILL = 0.6, 0.3
KEEPOUTS_F = []                         # no-copper areas of the microSD socket (rule areas inside the footprint)
FIXED_FIRST = ['CB', 'SW', 'FB', 'VBAT', 'SD_VDD', 'SD_DAT1', 'SD_DAT2', 'SD_CLK', 'SD_MOSI', 'SD_MISO', 'SD_CS']
ORDER = ['GND', 'CB', 'SW', 'FB', 'VIN', '+5V', 'VBAT', 'VBAT_F', 'VBUS', 'SD_GATE', 'SD_VDD', '+3V3',
         'CANH', 'CANL', 'SD_CLK', 'SD_MOSI', 'SD_MISO', 'SD_CS', 'SD_DAT1', 'SD_DAT2',
         'CAN_RX', 'CAN_TX', 'CAN_STB', 'VBAT_SENSE', 'SD_EN']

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
    def __init__(self, pads, keepouts=()):
        self.pads = pads; self.keepouts = list(keepouts)
        self.trk = {}; self.vias = []; self.segs = []
        self.inside_rects = [(0, 0, G.W, G.BAR), (G.NOTCH_X, 0, G.W, G.H)]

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

    @staticmethod
    def read_keepouts(board):
        out = []
        for fp in board.GetFootprints():
            for z in fp.Zones():
                if z.GetIsRuleArea() and z.IsOnLayer(pcbnew.F_Cu):
                    bb = z.GetBoundingBox(); out.append((ToMM(bb.GetLeft()), ToMM(bb.GetTop()), ToMM(bb.GetRight()), ToMM(bb.GetBottom())))
        return sorted(out)

    def _unused(self):
        if 0:
            pass
        # copper of routed nets: per layer, per (net) -> bool raster of track centre cells, by half width
        self.trk = {}           # (layer, net, hw) -> bool grid
        self.vias = []          # (ix, iy, net)
        self.segs = []          # (layer, net, w, [(x,y)...])
        inside = np.zeros((NY, NX), bool)
        self.inside_rects = [(0, 0, G.W, G.BAR), (G.NOTCH_X, 0, G.W, G.H)]

    def allowed(self, margin):
        a = np.zeros((NY, NX), bool)
        for (x0, y0, x1, y1) in self.inside_rects:
            ix0, iy0, ix1, iy1 = rect_cells(x0 + margin, y0 + margin, x1 - margin, y1 - margin)
            a[iy0:iy1 + 1, ix0:ix1 + 1] = True
        # the inner corner of the L: keep the margin towards the notch edges
        return a

    def blocked(self, net, r_own):
        """cells where the centre of a round object of radius r_own (net `net`) may NOT be"""
        out = np.zeros((2, NY, NX), bool)
        for l in (0, 1):
            m = ~self.allowed(EDGE + r_own)
            if l == 0:
                for (x0, y0, x1, y1) in self.keepouts:
                    d = r_own + 0.06
                    ix0, iy0, ix1, iy1 = rect_cells(x0 - d, y0 - d, x1 + d, y1 + d)
                    m[iy0:iy1 + 1, ix0:ix1 + 1] = True
            for p in self.pads:
                if l in p['layers'] and p['net'] != net:
                    x0, y0, x1, y1 = p['rect']; d = r_own + CLR
                    ix0, iy0, ix1, iy1 = rect_cells(x0 - d, y0 - d, x1 + d, y1 + d)
                    m[iy0:iy1 + 1, ix0:ix1 + 1] = True
            for (tl, tnet, hw), grid in self.trk.items():
                if tl == l and tnet != net and grid.any():
                    m |= ndimage.binary_dilation(grid, structure=disc(hw + CLR + r_own + 0.03))
            vg = np.zeros((NY, NX), bool)
            for (ix, iy, vnet) in self.vias:
                if vnet != net: vg[iy, ix] = True
            if vg.any():
                m |= ndimage.binary_dilation(vg, structure=disc(VIA_D / 2 + CLR + r_own + 0.03))
            out[l] = m
        return out

    def via_ok_map(self, net):
        bl = self.blocked(net, VIA_D / 2)
        ok = ~(bl[0] | bl[1])
        for p in self.pads:                       # no via in / next to any SMD pad, no via in own THT pad
            if net == 'GND' and p['net'] == 'GND' and p['ref'].startswith('J1-'): continue   # stitching in the big GND solder pads is fine
            x0, y0, x1, y1 = p['rect']; d = VIA_D / 2 + (0.1 if p['smd'] else 0.0)
            ix0, iy0, ix1, iy1 = rect_cells(x0 - d, y0 - d, x1 + d, y1 + d)
            ok[iy0:iy1 + 1, ix0:ix1 + 1] = False
        vg = np.zeros((NY, NX), bool)
        for (ix, iy, vnet) in self.vias: vg[iy, ix] = True
        if vg.any(): ok &= ~ndimage.binary_dilation(vg, structure=disc(VIA_D + 0.25))   # hole-to-hole
        return ok

    def pad_cells(self, p, shrink):
        x0, y0, x1, y1 = p['rect']
        sx = min(shrink, (x1 - x0) / 2 - 0.051); sy = min(shrink, (y1 - y0) / 2 - 0.051)
        if not p['smd']: sy = max(sy, 0.75)       # stay inside the oval of the offset THT pads
        return rect_cells(x0 + sx, y0 + sy, x1 - sx, y1 - sy)

    def route_net(self, net, width, fcost=1.0, bcost=1.06, via_cost=18.0):
        """Kruskal-style: every pad starts as its own component; components are joined one by one."""
        self.cost = (fcost, bcost, via_cost)
        pads = [p for p in self.pads if p['net'] == net]
        if len(pads) < 2: return 0
        hw = width / 2
        bl = self.blocked(net, hw); bl_thin = None
        comps = []
        for p in pads:
            c = np.zeros((2, NY, NX), bool)
            ix0, iy0, ix1, iy1 = self.pad_cells(p, min(hw, W_SIG / 2) if p['smd'] else hw)
            for l in p['layers']: c[l, iy0:iy1 + 1, ix0:ix1 + 1] = True
            comps.append(c)
        # merge components that already overlap (stacked pads)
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
            res = self.astar(comps[i], others, d, bl, via_ok); wd = width
            if res is None and width > W_SIG:
                wd = W_SIG
                if bl_thin is None: bl_thin = self.blocked(net, wd / 2)
                res = self.astar(comps[i], others, d, bl_thin, via_ok)
            if res is None:
                fails += 1; dead.append(comps.pop(i)); continue
            path = res
            self.commit(net, wd, path, comps[i])
            end = path[-1]
            j = next(k for k, o in enumerate(comps) if k != i and o[end])
            comps[j] |= comps[i]; comps.pop(i)
        return fails

    def fanout(self, net, width):
        """give every SMD pad of `net` on F its own via (plane connection) before the board fills up"""
        self.cost = (1.0, 1.0, 1e9); hw = width / 2; n = 0
        bl = self.blocked(net, hw)
        for p in [p for p in self.pads if p['net'] == net and p['smd'] and p['layers'] == [0]]:
            via_ok = self.via_ok_map(net) & ~bl[0] & ~bl[1]
            c = np.zeros((2, NY, NX), bool)
            ix0, iy0, ix1, iy1 = self.pad_cells(p, W_SIG / 2)
            c[0, iy0:iy1 + 1, ix0:ix1 + 1] = True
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
        INF = 1e18
        gs = np.full((2, NY, NX), INF)
        prev = {}
        pq = []
        # seed only the rim of the source component
        rim = src & ~np.stack([ndimage.binary_erosion(src[0]), ndimage.binary_erosion(src[1])])
        for l, y, x in np.argwhere(rim):
            gs[l, y, x] = 0.0
            heapq.heappush(pq, (dist[y, x], 0.0, int(l), int(y), int(x), -1))
        gs[src] = 0.0
        moves = [(1, 0, 1.0), (-1, 0, 1.0), (0, 1, 1.0), (0, -1, 1.0), (1, 1, 1.4142), (1, -1, 1.4142), (-1, 1, 1.4142), (-1, -1, 1.4142)]
        TURN = 0.4; LC = self.cost[:2]; VIA_COST = self.cost[2]
        while pq:
            f, gc, l, y, x, d = heapq.heappop(pq)
            if gc > gs[l, y, x] + 1e-9: continue
            if tgt[l, y, x]:
                path = [(l, y, x)]
                while (l, y, x) in prev:
                    l, y, x = prev[(l, y, x)]; path.append((l, y, x))
                return path[::-1]
            for i, (dx, dy, c) in enumerate(moves):
                nx, ny = x + dx, y + dy
                if nx < 0 or ny < 0 or nx >= NX or ny >= NY: continue
                if bl[l, ny, nx] and not tgt[l, ny, nx]: continue
                if dx and dy and (bl[l, y, nx] or bl[l, ny, x]): continue
                ng = gc + c * LC[l] + (TURN if (d != i and d != -1) else 0.0)
                if ng < gs[l, ny, nx] - 1e-9:
                    gs[l, ny, nx] = ng; prev[(l, ny, nx)] = (l, y, x)
                    heapq.heappush(pq, (ng + dist[ny, nx], ng, l, ny, nx, i))
            if via_ok[y, x] and not bl[1 - l, y, x]:
                ng = gc + VIA_COST
                if ng < gs[1 - l, y, x] - 1e-9:
                    gs[1 - l, y, x] = ng; prev[(1 - l, y, x)] = (l, y, x)
                    heapq.heappush(pq, (ng + dist[y, x], ng, 1 - l, y, x, -1))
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

def stitch(r, step=2.0, limit=60):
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
    pads, keepouts, seed = args
    import random
    rnd = random.Random(seed)
    sig = [n for n in ORDER if n not in FIXED_FIRST and n != 'GND']
    if seed: rnd.shuffle(sig)
    order = FIXED_FIRST + (['GND'] + sig if seed % 2 else sig + ['GND'])
    r = Router(pads, keepouts); fails = {}
    r.fanout('GND', 0.3)
    for net in order:
        if net == 'GND': f = r.route_net(net, 0.3, 1.0, 1.0, 6.0)
        else: f = r.route_net(net, W_PWR if net in G.POWER else W_SIG)
        if f: fails[net] = f
    n_routed = len(r.vias); stitch(r)
    ok = r.via_ok_map('GND')
    r.vias = [(x, y, n) for (x, y, n) in r.vias[:n_routed]] + [(x, y, 'GND*') for (x, y, n) in r.vias[n_routed:]]
    score = sum(v * (10 if k == 'GND' else 100) for k, v in fails.items())
    return score, seed, fails, r.segs, r.vias, ok

def add_zones(b):
    gnd = b.GetNetsByName()['GND']
    for lay in (pcbnew.F_Cu, pcbnew.B_Cu):
        z = pcbnew.ZONE(b); z.SetLayer(lay); z.SetNet(gnd)
        ol = z.Outline(); ol.NewOutline()
        for (x, y) in [(0, 0), (G.W, 0), (G.W, G.H), (G.NOTCH_X, G.H), (G.NOTCH_X, G.BAR), (0, G.BAR)]:
            ol.Append(FromMM(x), FromMM(y))
        z.SetLocalClearance(FromMM(0.25)); z.SetMinThickness(FromMM(0.2))
        z.SetPadConnection(pcbnew.ZONE_CONNECTION_THT_THERMAL)
        z.SetThermalReliefGap(FromMM(0.25)); z.SetThermalReliefSpokeWidth(FromMM(0.4))
        z.SetIslandRemovalMode(pcbnew.ISLAND_REMOVAL_MODE_ALWAYS)
        z.SetAssignedPriority(0); b.Add(z)
    pcbnew.ZONE_FILLER(b).Fill(b.Zones())

if __name__ == '__main__':
    from multiprocessing import Pool
    G.write_project(NAME + '.kicad_pro')
    pcbnew.SaveBoard(NAME + '.kicad_pcb', G.build())      # always start from the unrouted placement
    b = pcbnew.LoadBoard(NAME + '.kicad_pcb')
    pads = Router.read_pads(b)
    # argv[2] = number of net orderings to try, argv[3] = use exactly this ordering (reproducible build)
    import os, json
    seeds = [int(sys.argv[3])] if len(sys.argv) > 3 else range(int(sys.argv[2]) if len(sys.argv) > 2 else 8)
    with Pool(min(len(seeds), 8)) as pool:
        res = pool.map(attempt, [(pads, Router.read_keepouts(b), s) for s in seeds])
    for r in sorted(res, key=lambda r: r[0]): print('seed %2d score %4d fails %s  vias %d' % (r[1], r[0], r[2], len(r[4])))
    score, seed, fails, segs, vias, gnd_ok = min(res, key=lambda r: (r[0], len(r[4])))
    import json
    write_routes(b, segs, vias)
    add_zones(b)
    # tie every pour island to the opposite plane (uses the real filled polygons)
    for it in range(3):
        zones = {z.GetLayer(): z for z in b.Zones() if not z.GetIsRuleArea()}
        polys = {l: z.GetFilledPolysList(l) for l, z in zones.items()}
        def inside(ps, x, y, idx=-1):
            return all(ps.Contains(VECTOR2I(FromMM(x + dx), FromMM(y + dy)), idx) for dx, dy in ((0, 0), (.42, 0), (-.42, 0), (0, .42), (0, -.42)))
        added = []
        for l, ps in polys.items():
            other = polys[pcbnew.B_Cu if l == pcbnew.F_Cu else pcbnew.F_Cu]
            if ps.OutlineCount() < 2: continue
            for idx in range(ps.OutlineCount()):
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
    zones = {z.GetLayer(): z for z in b.Zones() if not z.GetIsRuleArea()}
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
    nc = b.GetDesignSettings().m_NetSettings.m_DefaultNetClass
    nc.SetClearance(FromMM(0.15)); nc.SetTrackWidth(FromMM(0.2)); nc.SetViaDiameter(FromMM(VIA_D)); nc.SetViaDrill(FromMM(VIA_DRILL))
    pcbnew.SaveBoard(NAME + '.kicad_pcb', b)
    pcbnew.WriteDRCReport(b, NAME + '_drc.rpt', pcbnew.EDA_UNITS_MILLIMETRES, True)
    print('chosen seed', seed, 'trace-level failures:', fails)
