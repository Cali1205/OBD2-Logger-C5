#!/usr/bin/python3
"""Fabrication outputs v2: Gerber/drill zip (4 layers), JLCPCB BOM + CPL per assembly variant, netlist."""
import csv, os, subprocess, zipfile, collections, shutil
import gen_pcb as G
N = 'obd2logger_v2'; OUT = 'fab'; shutil.rmtree(OUT, ignore_errors=True); os.makedirs(OUT + '/gerber')
run = lambda *a: subprocess.run(a, check=True, capture_output=True)
run('kicad-cli', 'pcb', 'export', 'gerbers', '-o', OUT + '/gerber/', '--layers',
    'F.Cu,In1.Cu,In2.Cu,B.Cu,F.Paste,B.Paste,F.Silkscreen,B.Silkscreen,F.Mask,B.Mask,Edge.Cuts', '--subtract-soldermask',
    '--no-x2', '--no-netlist', '--disable-aperture-macros', N + '.kicad_pcb')
run('kicad-cli', 'pcb', 'export', 'drill', '-o', OUT + '/gerber/', '--format', 'excellon', '--excellon-units', 'mm',
    '--excellon-separate-th', N + '.kicad_pcb')
for f in os.listdir(OUT + '/gerber'):
    p = OUT + '/gerber/' + f
    if f.endswith('.gbrjob') or (f.endswith('.drl') and not any(l.startswith('T') and 'C' in l for l in open(p))):
        os.remove(p)
with zipfile.ZipFile(OUT + '/%s_gerber.zip' % N, 'w', zipfile.ZIP_DEFLATED) as z:
    for f in sorted(os.listdir(OUT + '/gerber')): z.write(OUT + '/gerber/' + f, f)
run('kicad-cli', 'pcb', 'export', 'pos', '-o', OUT + '/pos_raw.csv', '--format', 'csv', '--units', 'mm', '--side', 'both', '--smd-only', N + '.kicad_pcb')
rows = {r['Ref']: r for r in csv.DictReader(open(OUT + '/pos_raw.csv'))}
os.remove(OUT + '/pos_raw.csv')
for v in G.VARIANTS:
    refs = G.variant_refs(v)
    with open(OUT + '/%s_CPL_%s.csv' % (N, v), 'w', newline='') as f:
        w = csv.writer(f); w.writerow(['Designator', 'Mid X', 'Mid Y', 'Layer', 'Rotation'])
        for ref in refs:
            r = rows[ref]; w.writerow([ref, r['PosX'] + 'mm', r['PosY'] + 'mm', 'Top' if r['Side'] == 'top' else 'Bottom', r['Rot']])
    grp = collections.OrderedDict()
    for ref in refs:
        p = G.P[ref]; grp.setdefault((p['val'], p['fp'], p['mpn'], p['lcsc'], p['desc']), []).append(ref)
    with open(OUT + '/%s_BOM_%s.csv' % (N, v), 'w', newline='') as f:
        w = csv.writer(f); w.writerow(['Comment', 'Designator', 'Footprint', 'LCSC Part #', 'MPN', 'Qty', 'Bemerkung'])
        for (val, fp, mpn, lcsc, desc), rs in grp.items(): w.writerow([val, ','.join(rs), fp, lcsc, mpn, len(rs), desc])
    print('%-5s %2d placements, %2d BOM lines' % (v, len(refs), len(grp)))
nets = collections.defaultdict(list)
for ref, p in G.P.items():
    for pin, n in p['pins'].items(): nets[n].append('%s.%s' % (ref, pin))
for pin, (label, n) in G.ZERO.items():
    if n: nets[n].append('M1.%d(%s)' % (pin, label))
for pin, (n, side) in G.OBD.items(): nets[n].append('J1.%d' % pin)
with open(OUT + '/%s_netlist.txt' % N, 'w') as f:
    for n in sorted(nets): f.write('%-11s %s\n' % (n, ' '.join(sorted(nets[n], key=lambda s: (s.split('.')[0], int(''.join(c for c in s.split('.')[1] if c.isdigit()) or 0))))))
print(len(nets), 'nets;', sorted(os.listdir(OUT + '/gerber')))
