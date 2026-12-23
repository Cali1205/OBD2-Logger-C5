"""DRC gate + fabrication outputs for v1.1: Gerber/drill zip, Reichelt parts list, netlist, previews.  Run with KiCad's Python."""
import collections, csv, json, os, shutil, subprocess, sys, zipfile
import pcbnew
import gen_pcb as G
N, OUT = G.NAME, 'fab'
CLI = os.path.join(os.path.dirname(sys.executable), 'kicad-cli')
def run(*a): subprocess.run((CLI, 'pcb') + a, check=True, capture_output=True)

shutil.rmtree(OUT, ignore_errors=True); os.makedirs(OUT + '/gerber')
run('drc', '--severity-all', '--format', 'json', '-o', OUT + '/drc.json', N + '.kicad_pcb')
drc = json.load(open(OUT + '/drc.json', encoding='utf-8')); os.remove(OUT + '/drc.json')
bad = [v for v in drc['violations'] if v['type'] != 'lib_footprint_issues'] + drc['unconnected_items']   # own footprints have no library
if bad: sys.exit('DRC not clean: ' + json.dumps(bad[:5], indent=1))

nets = collections.defaultdict(list)                    # what gen_pcb.py asks for ...
for ref, p in G.P.items():
    for pin, n in p['pins'].items(): nets[n].append('%s.%s' % (ref, pin))
for pin, (label, n) in G.ZERO.items():
    if n: nets[n].append('M1.%d' % pin)
for pin, (n, side) in G.OBD.items(): nets[n].append('J1.%d' % pin)
for i, t in enumerate(G.TEST, 1): nets[t[0]].append('TP%d.1' % i)
real = collections.defaultdict(set)                     # ... must be what the board file holds
for f in pcbnew.LoadBoard(N + '.kicad_pcb').GetFootprints():
    for p in f.Pads():
        if p.GetNetname(): real[p.GetNetname()].add('%s.%s' % (f.GetReference(), p.GetNumber()))
assert {k: set(v) for k, v in nets.items()} == dict(real), 'board file does not match gen_pcb.py'
with open(OUT + '/%s_netlist.txt' % N, 'w') as f:
    for n in sorted(nets): f.write('%-11s %s\n' % (n, ' '.join(sorted(nets[n]))))

run('export', 'gerbers', '-o', OUT + '/gerber/', '--layers', 'F.Cu,B.Cu,F.Paste,F.Silkscreen,B.Silkscreen,F.Mask,B.Mask,Edge.Cuts',
    '--subtract-soldermask', '--no-x2', '--no-netlist', '--disable-aperture-macros', N + '.kicad_pcb')
run('export', 'drill', '-o', OUT + '/gerber/', '--format', 'excellon', '--excellon-units', 'mm', '--excellon-separate-th', N + '.kicad_pcb')
with zipfile.ZipFile(OUT + '/%s_gerber.zip' % N, 'w', zipfile.ZIP_DEFLATED) as z:
    for f in sorted(os.listdir(OUT + '/gerber')):       # order portals trip over job files and drill files without holes
        p = OUT + '/gerber/' + f
        if not f.endswith('.gbrjob') and not (f.endswith('.drl') and not any(l.startswith('T') and 'C' in l for l in open(p))): z.write(p, f)
    names = z.namelist()
shutil.rmtree(OUT + '/gerber')

grp = collections.OrderedDict()
for ref, p in G.P.items(): grp.setdefault((p['val'], p['mpn'], p['order']), []).append(ref)
with open(OUT + '/%s_BOM_Reichelt.csv' % N, 'w', newline='', encoding='utf-8-sig') as f:
    w = csv.writer(f, delimiter=';'); w.writerow(['Qty', 'Reichelt article', 'Value', 'Type', 'Designator', 'Footprint', 'Purpose'])
    for (val, mpn, order), refs in grp.items():
        w.writerow([len(refs), order, val, mpn, ', '.join(refs), G.P[refs[0]]['fp'], ', '.join(dict.fromkeys(G.P[r]['desc'] for r in refs))])
for side in ('top', 'bottom'):
    run('render', '--side', side, '--quality', 'basic', '-w', '1400', '--height', '1400', '-o', OUT + '/preview_%s.png' % {'top': 'F_component_side', 'bottom': 'B_zero_side'}[side], N + '.kicad_pcb')
bare = pcbnew.LoadBoard(N + '.kicad_pcb')                # empty board: shows the names that the parts cover later
for f in bare.GetFootprints(): f.Models().clear()
pcbnew.SaveBoard(OUT + '/bare.kicad_pcb', bare)
run('render', '--side', 'top', '--quality', 'basic', '-w', '1400', '--height', '1400', '-o', OUT + '/preview_F_empty_board.png', OUT + '/bare.kicad_pcb')
for f in os.listdir(OUT):
    if f.startswith('bare.'): os.remove(OUT + '/' + f)
print(len(G.P), 'parts,', len(grp), 'BOM lines,', len(nets), 'nets, DRC clean;', names)
