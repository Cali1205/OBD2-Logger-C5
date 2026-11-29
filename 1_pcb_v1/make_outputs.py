#!/usr/bin/python3
"""Fabrication outputs: Gerber/drill zip, JLCPCB BOM + CPL, netlist, previews."""
import csv, os, subprocess, zipfile, collections
import gen_pcb as G
import shutil
N = 'obd2logger'; OUT = 'fab'; shutil.rmtree(OUT + '/gerber', ignore_errors=True); os.makedirs(OUT + '/gerber')
run = lambda *a: subprocess.run(a, check=True, capture_output=True)
run('kicad-cli', 'pcb', 'export', 'gerbers', '-o', OUT + '/gerber/', '--layers',
    'F.Cu,B.Cu,F.Paste,F.Silkscreen,B.Silkscreen,F.Mask,B.Mask,Edge.Cuts', '--subtract-soldermask',
    '--no-x2', '--no-netlist', '--disable-aperture-macros', N + '.kicad_pcb')
run('kicad-cli', 'pcb', 'export', 'drill', '-o', OUT + '/gerber/', '--format', 'excellon', '--excellon-units', 'mm',
    '--excellon-separate-th', N + '.kicad_pcb')
# Order portals trip over files they cannot classify: no job file, and no drill file without holes.
for f in os.listdir(OUT + '/gerber'):
    p = OUT + '/gerber/' + f
    if f.endswith('.gbrjob') or (f.endswith('.drl') and not any(l.startswith('T') and 'C' in l for l in open(p))):
        os.remove(p)
with zipfile.ZipFile(OUT + '/%s_gerber.zip' % N, 'w', zipfile.ZIP_DEFLATED) as z:
    for f in sorted(os.listdir(OUT + '/gerber')): z.write(OUT + '/gerber/' + f, f)
# pick-and-place
run('kicad-cli', 'pcb', 'export', 'pos', '-o', OUT + '/pos_raw.csv', '--format', 'csv', '--units', 'mm', '--side', 'front', '--smd-only', N + '.kicad_pcb')
rows = list(csv.DictReader(open(OUT + '/pos_raw.csv')))
with open(OUT + '/%s_CPL_JLCPCB.csv' % N, 'w', newline='') as f:
    w = csv.writer(f); w.writerow(['Designator', 'Mid X', 'Mid Y', 'Layer', 'Rotation'])
    for r in rows: w.writerow([r['Ref'], r['PosX'] + 'mm', r['PosY'] + 'mm', 'Top', r['Rot']])
os.remove(OUT + '/pos_raw.csv')
# BOM (SMD assembly)
grp = collections.OrderedDict()
for ref, p in G.P.items(): grp.setdefault((p['val'], p['fp'], p['mpn'], p['lcsc'], p['desc']), []).append(ref)
with open(OUT + '/%s_BOM_JLCPCB.csv' % N, 'w', newline='') as f:
    w = csv.writer(f); w.writerow(['Comment', 'Designator', 'Footprint', 'LCSC Part #', 'MPN', 'Qty', 'Bemerkung'])
    for (val, fp, mpn, lcsc, desc), refs in grp.items(): w.writerow([val, ','.join(refs), fp, lcsc, mpn, len(refs), desc])
# netlist (single source of truth = gen_pcb.py)
nets = collections.defaultdict(list)
for ref, p in G.P.items():
    for pin, n in p['pins'].items(): nets[n].append('%s.%s' % (ref, pin))
for pin, (label, n) in G.ZERO.items():
    if n: nets[n].append('M1.%d(%s)' % (pin, label))
for pin, (n, side) in G.OBD.items(): nets[n].append('J1.%d' % pin)
with open(OUT + '/%s_netlist.txt' % N, 'w') as f:
    for n in sorted(nets): f.write('%-11s %s\n' % (n, ' '.join(sorted(nets[n]))))
print(len(rows), 'placements,', len(grp), 'BOM lines,', len(nets), 'nets;', sorted(os.listdir(OUT + '/gerber')))
