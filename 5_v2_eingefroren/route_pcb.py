#!/usr/bin/python3
"""Grid maze router (A*, 0.1 mm grid) for the 4-layer v2 board:  F.Cu | In1 = GND plane | In2.Cu | B.Cu
Routes on F / In2 / B with through vias, ties every GND pad to the plane, pours GND on all layers, runs DRC.
Always starts from the unrouted placement of gen_pcb.py.

usage: route_pcb.py <name> <n_orders> [<seed>]
"""
import sys, heapq, math, random
import numpy as np
from scipy import ndimage
import pcbnew
from pcbnew import FromMM, ToMM, VECTOR2I
import gen_pcb as G

NAME = sys.argv[1] if len(sys.argv) > 1 else 'obd2logger_v2'
g = 0.1
NX, NY = int(round(G.W / g)) + 1, int(round(G.H / g)) + 1
NL = 3
KLAY = [pcbnew.F_Cu, pcbnew.In2_Cu, pcbnew.B_Cu]
CLR, EDGE = 0.16, 0.35
W_SIG = 0.2
VIA_D, VIA_DRILL = 0.6, 0.3
LCOST = (1.0, 1.0, 1.04)
WIDTHS = {'VMOD': [0.5, 0.4, 0.25], 'VIN': [0.5, 0.4, 0.25], '+5V': [0.5, 0.4, 0.25], 'SW': [0.5, 0.4], 'SW2': [0.5, 0.4]}
RFW = 0.35                                 # ~50 Ohm microstrip over In1 with JLC04161H-7628 (0.21 mm prepreg)
FIRST = ['SIM_CLK', 'SIM_IO', 'SIM_RST', 'VSIM', 'CB', 'SW', 'FB', 'CB2', 'SW2', 'FB2', 'VBAT', 'CANH', 'CANL', 'PERI_GATE',
         'CAN_TX', 'CAN_RX', 'SD_DAT1', 'SD_DAT2', 'SD_CLK', 'SD_MOSI', 'SD_MISO', 'SD_CS', 'VMOD', 'VIN']

def disc(r_mm):
    R = int(math.ceil(r_mm / g - 1e-9))
    yy, xx = np.mgrid[-R:R + 1, -R:R + 1]
    return (xx * xx + yy * yy) * g * g <= r_mm * r_mm + 1e-9

def rect_cells(x0, y0, x1, y1):
    ix0, ix1 = int(math.ceil(x0 / g - 1e-6)), int(math.floor(x1 / g + 1e-6))
    iy0, iy1 = int(math.ceil(y0 / g - 1e-6)), int(math.floor(y1 / g + 1e-6))
    return max(ix0, 0), max(iy0, 0), min(ix1, NX - 1), min(iy1, NY - 1)

def read_pads(board):
    pads = []
    for fp in board.GetFootprints():
        for p in fp.Pads():
            layers = [i for i, l in enumerate(KLAY) if p.IsOnLayer(l)]
            if not layers: continue                        # paste-only apertures
            bb = p.GetBoundingBox()
            pads.append(dict(net=p.GetNetname(), layers=layers, ref=fp.GetReference() + '-' + p.GetNumber(),
                             rect=(ToMM(bb.GetLeft()), ToMM(bb.GetTop()), ToMM(bb.GetRight()), ToMM(bb.GetBottom()))))
    pads.sort(key=lambda p: (p['ref'], p['rect']))
    return pads

def read_keepouts(board):
    out = []
    for fp in board.GetFootprints():
        for z in fp.Zones():
            if z.GetIsRuleArea():
                bb = z.GetBoundingBox()
                out.append((tuple(i for i, l in enumerate(KLAY) if z.IsOnLayer(l)),
                            (ToMM(bb.GetLeft()), ToMM(bb.GetTop()), ToMM(bb.GetRight()), ToMM(bb.GetBottom()))))
    return sorted(out)

class Router:
    def __init__(self, pads, keepouts):
        self.pads = pads; self.keepouts = keepouts
        self.trk = {}; self.vias = []; self.segs = []; self._static = {}
        self.inside_rects = [(0, 0, G.W, G.BAR), (G.NOTCH_X, 0, G.W, G.H)]

    def static(self, net, r_own):
        """edge, keep-outs and foreign pads: does not change while routing"""
        key = (net, round(r_own, 3))
        if key not in self._static:
            a = np.zeros((NY, NX), bool)
            for (x0, y0, x1, y1) in self.inside_rects:
                m = EDGE + r_own
                ix0, iy0, ix1, iy1 = rect_cells(x0 + m, y0 + m, x1 - m, y1 - m); a[iy0:iy1 + 1, ix0:ix1 + 1] = True
            out = np.repeat((~a)[None], NL, 0)
            for (lays, (x0, y0, x1, y1)) in self.keepouts:
                d = r_own + 0.06
                ix0, iy0, ix1, iy1 = rect_cells(x0 - d, y0 - d, x1 + d, y1 + d)
                for l in lays: out[l, iy0:iy1 + 1, ix0:ix1 + 1] = True
            for p in self.pads:
                if p['net'] != net:
                    x0, y0, x1, y1 = p['rect']; d = r_own + CLR
                    ix0, iy0, ix1, iy1 = rect_cells(x0 - d, y0 - d, x1 + d, y1 + d)
                    for l in p['layers']: out[l, iy0:iy1 + 1, ix0:ix1 + 1] = True
            self._static[key] = out
        return self._static[key]

    def blocked(self, net, r_own):
        out = self.static(net, r_own).copy()
        for (tl, tnet, hw), grid in self.trk.items():
            if tnet != net and grid.any():
                out[tl] |= ndimage.binary_dilation(grid, structure=disc(hw + CLR + r_own + 0.03))
        vg = np.zeros((NY, NX), bool)
        for (ix, iy, vnet) in self.vias:
            if vnet.rstrip('*') != net: vg[iy, ix] = True
        if vg.any(): out |= ndimage.binary_dilation(vg, structure=disc(VIA_D / 2 + CLR + r_own + 0.03))[None]
        return out

    def via_ok_map(self, net):
        ok = ~self.blocked(net, VIA_D / 2).any(0)
        for p in self.pads:                                  # no via in or right next to an SMD pad
            if net == 'GND' and p['net'] == 'GND' and p['ref'].startswith('J1-'): continue
            x0, y0, x1, y1 = p['rect']; d = VIA_D / 2 + 0.1
            ix0, iy0, ix1, iy1 = rect_cells(x0 - d, y0 - d, x1 + d, y1 + d)
            ok[iy0:iy1 + 1, ix0:ix1 + 1] = False
        vg = np.zeros((NY, NX), bool)
        for (ix, iy, vnet) in self.vias: vg[iy, ix] = True
        if vg.any(): ok &= ~ndimage.binary_dilation(vg, structure=disc(VIA_D + 0.25))
        return ok

    def pad_cells(self, p, shrink):
        x0, y0, x1, y1 = p['rect']
        sx = min(shrink, (x1 - x0) / 2 - 0.051); sy = min(shrink, (y1 - y0) / 2 - 0.051)
        return rect_cells(x0 + sx, y0 + sy, x1 - sx, y1 - sy)

    def pad_comp(self, p, hw):
        c = np.zeros((NL, NY, NX), bool)
        ix0, iy0, ix1, iy1 = self.pad_cells(p, min(hw, W_SIG / 2))
        for l in p['layers']: c[l, iy0:iy1 + 1, ix0:ix1 + 1] = True
        return c

    def route_net(self, net, widths, via_cost=18.0, layers=None):
        self.vc = via_cost; self.lay_ok = layers
        pads = [p for p in self.pads if p['net'] == net]
        if len(pads) < 2: return 0
        bls = {}
        comps = [self.pad_comp(p, widths[0] / 2) for p in pads]
        fails = 0
        while len(comps) > 1:
            best = None
            for i, c in enumerate(comps):
                others = np.zeros((NL, NY, NX), bool)
                for j, o in enumerate(comps):
                    if j != i: others |= o
                d = ndimage.distance_transform_edt(~others.any(0))
                dm = d[c.any(0)].min()
                if best is None or dm < best[0]: best = (dm, i, others, d)
            _, i, others, d = best
            via_ok = self.via_ok_map(net) if via_cost < 1e8 else np.zeros((NY, NX), bool)
            res = None
            for wd in widths:
                if wd not in bls: bls[wd] = self.blocked(net, wd / 2)
                res = self.astar(comps[i], others, d, bls[wd], via_ok)
                if res is not None: break
            if res is None:
                fails += 1; comps.pop(i); continue
            self.commit(net, wd, res, comps[i])
            end = res[-1]
            j = next(k for k, o in enumerate(comps) if k != i and o[end])
            comps[j] |= comps[i]; comps.pop(i)
        return fails

    def ground(self, first_pass):
        """tie GND pads to the In1 plane: pass 1 = own via next to the pad, pass 2 = track to anything already tied"""
        net = 'GND'; self.lay_ok = None; n = [0, 0, 0]
        if first_pass:
            self.anch = np.zeros((NL, NY, NX), bool); self.gdone = set()
        bl = self.blocked(net, 0.15)
        via_ok = self.via_ok_map(net)
        yy, xx = np.ogrid[:NY, :NX]
        for (ix, iy, vnet) in self.vias:
            if vnet.rstrip('*') == 'GND': self.anch[:, iy, ix] = True
        gp = [p for p in self.pads if p['net'] == net]
        for p in gp:
            if p['ref'] in self.gdone: continue
            perim = p['ref'].startswith('U4-') and int(p['ref'][3:]) < 65
            c = self.pad_comp(p, 0.15); l = p['layers'][0]
            if first_pass and not perim:
                self.vc = 1e9
                vo = via_ok & ~bl.any(0)
                tgt = np.zeros((NL, NY, NX), bool); tgt[l] = vo
                d = ndimage.distance_transform_edt(~vo)
                if d[c[l]].min() <= 25:
                    path = self.astar(c, tgt, d, bl, np.zeros((NY, NX), bool))
                    if path is not None and len(path) <= 60:
                        self.commit(net, 0.3, path, c)
                        _, y, x = path[-1]; self.vias.append((x, y, net)); n[0] += 1
                        via_ok &= ((xx - x) ** 2 + (yy - y) ** 2) * g * g > (VIA_D + 0.25) ** 2
                        self.anch |= c; self.anch[:, y, x] = True; self.gdone.add(p['ref'])
                        if p['ref'].startswith('J1-'):                       # second via in the big solder pads
                            vo2 = via_ok & ~bl.any(0) & c[l]
                            if vo2.any():
                                y2, x2 = max(np.argwhere(vo2), key=lambda q: abs(q[0] - y) + abs(q[1] - x))
                                self.vias.append((int(x2), int(y2), net)); self.anch[:, y2, x2] = True
                                via_ok &= ((xx - x2) ** 2 + (yy - y2) ** 2) * g * g > (VIA_D + 0.25) ** 2
            elif not first_pass:
                self.vc = 8.0
                tgt = self.anch & ~c
                if not tgt.any(): n[2] += 1; continue
                d = ndimage.distance_transform_edt(~tgt.any(0))
                path = self.astar(c, tgt, d, bl, self.via_ok_map(net))
                if path is None: n[2] += 1; continue
                nv = len(self.vias)
                self.commit(net, 0.3, path, c); self.anch |= c; n[1] += 1; self.gdone.add(p['ref'])
                for (ix, iy, _) in self.vias[nv:]: self.anch[:, iy, ix] = True
        return n

    def astar(self, src, tgt, dist, bl, via_ok):
        INF = 1e18
        gs = np.full((NL, NY, NX), INF); prev = {}; pq = []
        rim = src & ~np.stack([ndimage.binary_erosion(src[l]) for l in range(NL)])
        for l, y, x in np.argwhere(rim):
            if self.lay_ok and l not in self.lay_ok: continue
            gs[l, y, x] = 0.0; heapq.heappush(pq, (dist[y, x], 0.0, int(l), int(y), int(x), -1))
        gs[src] = 0.0
        moves = [(1, 0, 1.0), (-1, 0, 1.0), (0, 1, 1.0), (0, -1, 1.0), (1, 1, 1.4142), (1, -1, 1.4142), (-1, 1, 1.4142), (-1, -1, 1.4142)]
        TURN = 0.4; VC = self.vc
        lays = [l for l in range(NL) if not self.lay_ok or l in self.lay_ok]
        while pq:
            f, gc, l, y, x, d = heapq.heappop(pq)
            if gc > gs[l, y, x] + 1e-9: continue
            if tgt[l, y, x]:
                path = [(l, y, x)]
                while (l, y, x) in prev:
                    l, y, x = prev[(l, y, x)]; path.append((l, y, x))
                return path[::-1]
            lc = LCOST[l]
            for i, (dx, dy, c) in enumerate(moves):
                nx, ny = x + dx, y + dy
                if nx < 0 or ny < 0 or nx >= NX or ny >= NY: continue
                if bl[l, ny, nx] and not tgt[l, ny, nx]: continue
                if dx and dy and (bl[l, y, nx] or bl[l, ny, x]): continue
                ng = gc + c * lc + (TURN if (d != i and d != -1) else 0.0)
                if ng < gs[l, ny, nx] - 1e-9:
                    gs[l, ny, nx] = ng; prev[(l, ny, nx)] = (l, y, x)
                    heapq.heappush(pq, (ng + dist[ny, nx], ng, l, ny, nx, i))
            if via_ok[y, x] and VC < 1e8:
                for l2 in lays:
                    if l2 == l or bl[l2, y, x]: continue
                    ng = gc + VC
                    if ng < gs[l2, y, x] - 1e-9:
                        gs[l2, y, x] = ng; prev[(l2, y, x)] = (l, y, x)
                        heapq.heappush(pq, (ng + dist[y, x], ng, l2, y, x, -1))
        return None

    def commit(self, net, width, path, tree):
        hw = width / 2; run = [path[0]]
        def flush(run):
            if len(run) < 2: return
            l = run[0][0]
            grid = self.trk.setdefault((l, net, hw), np.zeros((NY, NX), bool))
            for (_, y, x) in run: grid[y, x] = True; tree[l, y, x] = True
            pts = [run[0]]
            for a, bb, c in zip(run, run[1:], run[2:]):
                if (bb[1] - a[1], bb[2] - a[2]) != (c[1] - bb[1], c[2] - bb[2]): pts.append(bb)
            pts.append(run[-1])
            self.segs.append((l, net, width, [(p[2] * g, p[1] * g) for p in pts]))
        for a, bb in zip(path, path[1:]):
            if a[0] != bb[0]:
                flush(run); self.vias.append((a[2], a[1], net)); tree[:, a[1], a[2]] = True; run = [bb]
            else: run.append(bb)
        flush(run)

def stitch(r, step=2.5, limit=90):
    ok = r.via_ok_map('GND'); n = 0; k = int(round(step / g))
    yy, xx = np.ogrid[:NY, :NX]
    for iy in range(k // 2, NY, k):
        for ix in range(k // 2, NX, k):
            best = None
            for dy in range(-k // 3, k // 3 + 1, 2):
                for dx in range(-k // 3, k // 3 + 1, 2):
                    y, x = iy + dy, ix + dx
                    if 0 <= y < NY and 0 <= x < NX and ok[y, x]:
                        d = abs(dx) + abs(dy)
                        if best is None or d < best[0]: best = (d, y, x)
            if best and n < limit:
                _, y, x = best; r.vias.append((x, y, 'GND*')); n += 1
                ok &= ((xx - x) ** 2 + (yy - y) ** 2) * g * g > (VIA_D + 0.3) ** 2
    return n

def attempt(args):
    pads, keepouts, seed = args
    rnd = random.Random(seed)
    names = sorted(set(p['net'] for p in pads if p['net']))
    rest = [n for n in names if n not in FIRST and n not in G.RF and n != 'GND']
    pw = [n for n in rest if n in G.POWER]; sig = [n for n in rest if n not in G.POWER]
    if seed: rnd.shuffle(sig); rnd.shuffle(pw)
    r = Router(pads, keepouts); fails = {}; log = []
    for net in G.RF:                                               # short, single layer, no vias
        lay = next(p['layers'] for p in pads if p['net'] == net)
        f = r.route_net(net, [RFW], via_cost=1e9, layers=tuple(lay))
        if f: fails[net] = f
    order = [n for n in FIRST if n in names] + (pw + sig if seed % 2 == 0 else sig + pw)
    if seed % 4 < 2: log.append(('gnd1', r.ground(True)))
    for net in order:
        if seed % 4 >= 2 and net == 'VMOD': log.append(('gnd1', r.ground(True)))
        f = r.route_net(net, WIDTHS.get(net, [0.4, 0.25] if net in G.POWER else [W_SIG]))
        if f: fails[net] = f
    n2 = r.ground(False); log.append(('gnd2', n2))
    if n2[2]: fails['GND'] = n2[2]
    stitch(r)
    ok = r.via_ok_map('GND')
    score = sum(v * (10 if k == 'GND' else 100) for k, v in fails.items())
    return score, seed, fails, r.segs, r.vias, ok, log

STITCH = set()
def write_routes(b, segs, vias):
    nets = b.GetNetsByName()
    for (l, net, w, pts) in segs:
        for (x1, y1), (x2, y2) in zip(pts, pts[1:]):
            t = pcbnew.PCB_TRACK(b); t.SetStart(G.mm(x1, y1)); t.SetEnd(G.mm(x2, y2))
            t.SetWidth(FromMM(w)); t.SetLayer(KLAY[l]); t.SetNet(nets[net]); b.Add(t)
    for (ix, iy, net) in vias:
        if net == 'GND*': STITCH.add((ix, iy)); net = 'GND'
        v = pcbnew.PCB_VIA(b); v.SetPosition(G.mm(ix * g, iy * g)); v.SetWidth(FromMM(VIA_D)); v.SetDrill(FromMM(VIA_DRILL))
        v.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu); v.SetNet(nets[net]); b.Add(v)

ZL = [pcbnew.F_Cu, pcbnew.In1_Cu, pcbnew.In2_Cu, pcbnew.B_Cu]
def add_zones(b):
    gnd = b.GetNetsByName()['GND']
    for lay in ZL:
        z = pcbnew.ZONE(b); z.SetLayer(lay); z.SetNet(gnd)
        ol = z.Outline(); ol.NewOutline()
        for (x, y) in G.OUTLINE: ol.Append(FromMM(x), FromMM(y))
        z.SetLocalClearance(FromMM(0.2 if lay == pcbnew.In1_Cu else 0.25)); z.SetMinThickness(FromMM(0.2))
        z.SetPadConnection(pcbnew.ZONE_CONNECTION_THT_THERMAL)
        z.SetThermalReliefGap(FromMM(0.25)); z.SetThermalReliefSpokeWidth(FromMM(0.4))
        z.SetIslandRemovalMode(pcbnew.ISLAND_REMOVAL_MODE_ALWAYS)
        z.SetAssignedPriority(0); b.Add(z)
    pcbnew.ZONE_FILLER(b).Fill(b.Zones())

def islands(b):
    """union-find over (layer, filled outline) joined by GND vias; returns polys, find(), main root"""
    polys = {z.GetLayer(): z.GetFilledPolysList(z.GetLayer()) for z in b.Zones() if not z.GetIsRuleArea()}
    parent = {}
    def find(a):
        parent.setdefault(a, a)
        while parent[a] != a: a = parent[a]
        return a
    def node(l, pos):
        ps = polys[l]
        for idx in range(ps.OutlineCount()):
            if ps.Contains(pos, idx): return (l, idx)
        return None
    gv = [t for t in b.GetTracks() if t.GetClass() == 'PCB_VIA' and t.GetNetname() == 'GND']
    vn = {}
    for v in gv:
        ns = [n for n in (node(l, v.GetPosition()) for l in ZL) if n]; vn[v] = ns
        for a in ns[1:]: parent[find(a)] = find(ns[0])
    p1 = polys[pcbnew.In1_Cu]
    big = max(range(p1.OutlineCount()), key=lambda i: p1.Outline(i).Area())
    return polys, find, find((pcbnew.In1_Cu, big)), vn

if __name__ == '__main__':
    from multiprocessing import Pool
    G.write_project(NAME + '.kicad_pro')
    pcbnew.SaveBoard(NAME + '.kicad_pcb', G.build())
    b = pcbnew.LoadBoard(NAME + '.kicad_pcb')
    pads = read_pads(b); ko = read_keepouts(b)
    seeds = [int(sys.argv[3])] if len(sys.argv) > 3 else range(int(sys.argv[2]) if len(sys.argv) > 2 else 2)
    with Pool(min(len(seeds), 2)) as pool:
        res = pool.map(attempt, [(pads, ko, s) for s in seeds], chunksize=1)
    for r in sorted(res, key=lambda r: r[0]): print('seed %2d score %4d fails %s vias %d %s' % (r[1], r[0], r[2], len(r[4]), r[6]), flush=True)
    score, seed, fails, segs, vias, gnd_ok, log = min(res, key=lambda r: (r[0], len(r[4])))
    write_routes(b, segs, vias)
    add_zones(b)
    yy, xx = np.ogrid[:NY, :NX]
    def inside(ps, x, y, idx=-1):
        return all(ps.Contains(VECTOR2I(FromMM(x + dx), FromMM(y + dy)), idx) for dx, dy in ((0, 0), (.42, 0), (-.42, 0), (0, .42), (0, -.42)))
    for it in range(4):                                   # tie pour islands to the main plane
        polys, find, main, _ = islands(b); added = []
        mains = [(l, i) for l in ZL for i in range(polys[l].OutlineCount()) if find((l, i)) == main]
        for l in ZL:
            ps = polys[l]
            for idx in range(ps.OutlineCount()):
                if find((l, idx)) == main: continue
                bb = ps.Outline(idx).BBox()
                x0, y0, x1, y1 = (int(ToMM(v) / g) for v in (bb.GetLeft(), bb.GetTop(), bb.GetRight(), bb.GetBottom()))
                done = False
                for iy in range(max(y0, 0), min(y1, NY - 1) + 1, 2):
                    for ix in range(max(x0, 0), min(x1, NX - 1) + 1, 2):
                        if gnd_ok[iy, ix] and inside(ps, ix * g, iy * g, idx) and any(inside(polys[ml], ix * g, iy * g, mi) for ml, mi in mains if ml != l):
                            added.append((ix, iy, 'GND*')); done = True
                            gnd_ok &= ((xx - ix) ** 2 + (yy - iy) ** 2) * g * g > (VIA_D + 0.3) ** 2
                            break
                    if done: break
        if not added: break
        write_routes(b, [], added); pcbnew.ZONE_FILLER(b).Fill(b.Zones())
        print('island stitching pass', it, '+%d vias' % len(added), flush=True)
    polys, find, main, vn = islands(b); nrm = 0
    for v, ns in vn.items():
        key = (int(round(ToMM(v.GetPosition().x) / g)), int(round(ToMM(v.GetPosition().y) / g)))
        if key in STITCH and not any(find(a) == main for a in ns): b.Remove(v); nrm += 1
    if nrm: pcbnew.ZONE_FILLER(b).Fill(b.Zones()); print('removed', nrm, 'orphan stitching vias')
    b.BuildConnectivity()
    nc = b.GetDesignSettings().m_NetSettings.m_DefaultNetClass
    nc.SetClearance(FromMM(0.15)); nc.SetTrackWidth(FromMM(0.2)); nc.SetViaDiameter(FromMM(VIA_D)); nc.SetViaDrill(FromMM(VIA_DRILL))
    pcbnew.SaveBoard(NAME + '.kicad_pcb', b)
    pcbnew.WriteDRCReport(b, NAME + '_drc.rpt', pcbnew.EDA_UNITS_MILLIMETRES, True)
    print('chosen seed', seed, 'trace-level failures:', fails)
