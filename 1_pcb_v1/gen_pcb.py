#!/usr/bin/python3
"""OBD2 logger carrier board for Waveshare ESP32-C5-Zero -- board generator (KiCad 7 pcbnew API).

Stage 1 (this file):   footprints + nets + outline  ->  obd2logger.kicad_pcb (unrouted)
Stage 2 (route_pcb.py): routing, GND pours, DRC

KiCad view convention: F.Cu = SMD assembly side = physical BOTTOM of the dongle
(OBD pin row 9..16).  B.Cu = side carrying the ESP32-C5-Zero (OBD pin row 1..8).
Connector edge is y = 0.
"""
import json, sys, re
import pcbnew
from pcbnew import FromMM, VECTOR2I

LIB = '/usr/share/kicad/footprints/'
OUT = sys.argv[1] if len(sys.argv) > 1 else 'obd2logger'

W, H, BAR, NOTCH_X = 40.0, 40.0, 19.0, 16.6
CX = W / 2
# ESP32-C5-Zero: 28 x 18 mm, USB edge flush with board edge x = W
Z_Y0 = BAR + 2.0                       # module edge towards connector
Z_ROW_A = Z_Y0 + 1.38                  # TX row   (pins 18..10)
Z_ROW_B = Z_Y0 + 18.0 - 1.38           # 5V row   (pins 1..9)
Z_X = [W - 1.59 - 2.54 * k for k in range(9)]

# --------------------------------------------------------------------------- netlist
# ref: (lib, footprint, value, x, y, rot, {pad: net}, mpn, lcsc, description)
P = {}
def part(ref, lib, fp, val, x, y, rot, pins, mpn='', lcsc='', desc=''):
    P[ref] = dict(lib=lib, fp=fp, val=val, x=x, y=y, rot=rot, pins=pins, mpn=mpn, lcsc=lcsc, desc=desc)

R, C = 'Resistor_SMD', 'Capacitor_SMD'
R0603, C0603, C0805, C1206 = 'R_0603_1608Metric', 'C_0603_1608Metric', 'C_0805_2012Metric', 'C_1206_3216Metric'

# --- input protection
part('F1', 'Fuse', 'Fuse_1812_4532Metric', 'PTC 0.5A/60V', 5.0, 11.8, 0, {'1': 'VBAT', '2': 'VBAT_F'},
     'mSMD050-60V (o.ae. 1812 PTC, Ihold 0.5 A, >=33 V)', '', 'Ruecksetzbare Sicherung')
part('D5', 'Diode_SMD', 'D_SMB', 'SMBJ33A', 13.2, 12.0, 0, {'1': 'VBAT_F', '2': 'GND'},
     'SMBJ33A', '', 'TVS 600 W unidirektional, 33 V Standoff')
part('D1', 'Diode_SMD', 'D_SOD-123', 'B5819W', 5.5, 16.0, 0, {'1': 'VIN', '2': 'VBAT_F'},
     'B5819W', 'C8598', 'Schottky 40 V/1 A, Verpolschutz')
# --- buck 12 V -> 5.15 V
part('C1', C, C1206, '4.7uF/50V', 23.7, 29.75, 0, {'1': 'GND', '2': 'VIN'}, 'CL31A475KBHNNNE', 'C29823', 'X5R/X7R 50 V')
part('C2', C, C1206, '4.7uF/50V', 20.3, 32.4, 0, {'1': 'VIN', '2': 'GND'}, 'CL31A475KBHNNNE', 'C29823', 'X5R/X7R 50 V')
part('U1', 'Package_TO_SOT_SMD', 'TSOT-23-6', 'LMR16006XDDCR', 24.0, 26.75, 0,
     {'1': 'CB', '2': 'GND', '3': 'FB', '4': 'SHDN', '5': 'VIN', '6': 'SW'},
     'LMR16006XDDCR', 'C87080', 'Buck 4-60 V, 0.6 A, 700 kHz, Iq 28 uA')
part('C4', C, C0603, '100nF/50V', 24.0, 24.1, 0, {'1': 'CB', '2': 'SW'}, 'CC0603KRX7R9BB104', 'C14663', 'Bootstrap')
part('D2', 'Diode_SMD', 'D_SMA', 'SS16', 27.9, 27.6, 270, {'1': 'SW', '2': 'GND'},
     'SS16 (60 V/1 A Schottky, SMA)', '', 'Freilaufdiode')
part('L1', 'Inductor_SMD', 'L_Sunlord_SWPA5040S', '22uH', 32.7, 26.6, 0, {'1': 'SW', '2': '+5V'},
     'SWPA5040S220MT', '', '22 uH, Isat >= 1.2 A, 5x5x4 mm geschirmt')
part('C5', C, C0805, '10uF/25V', 37.2, 25.4, 90, {'1': '+5V', '2': 'GND'}, 'CL21A106KAYNNNE', 'C15850', '')
part('C6', C, C0805, '10uF/25V', 37.2, 28.9, 90, {'1': 'GND', '2': '+5V'}, 'CL21A106KAYNNNE', 'C15850', '')
part('R2', R, R0603, '270k 1%', 20.3, 25.5, 0, {'1': '+5V', '2': 'FB'}, '0603WAF2703T5E', '', 'FB oben')
part('R3', R, R0603, '47k 1%', 20.3, 27.2, 0, {'1': 'GND', '2': 'FB'}, '0603WAF4702T5E', 'C25819', 'FB unten')
part('D3', 'Diode_SMD', 'D_SOD-123', 'B5819W', 36.5, 32.6, 180, {'1': 'VBUS', '2': '+5V'},
     'B5819W', 'C8598', 'Entkopplung Buck <-> USB-VBUS')
# --- CAN
part('U2', 'Package_SO', 'SOIC-8_3.9x4.9mm_P1.27mm', 'TJA1042T/3', 19.6, 5.5, 90,
     {'1': 'CAN_TX', '2': 'GND', '3': '+5V', '4': 'CAN_RX', '5': '+3V3', '6': 'CANL', '7': 'CANH', '8': 'CAN_STB'},
     'TJA1042T/3/1J', 'C132227', 'HS-CAN-Transceiver, VIO 3.3 V, standby with bus wake')
part('C7', C, C0603, '100nF/50V', 19.9, 10.4, 0, {'1': '+5V', '2': 'GND'}, 'CC0603KRX7R9BB104', 'C14663', '')
part('C8', C, C0603, '100nF/50V', 20.5, 0.95, 0, {'1': 'GND', '2': '+3V3'}, 'CC0603KRX7R9BB104', 'C14663', '')
part('D4', 'Package_TO_SOT_SMD', 'SOT-23', 'NUP2105L', 10.0, 4.0, 180, {'1': 'CANH', '2': 'CANL', '3': 'GND'},
     'NUP2105LT1G', '', 'CAN-ESD-Schutz')
# --- battery voltage sense
part('R4', R, R0603, '470k 1%', 9.5, 16.0, 0, {'1': 'VBAT_F', '2': 'VBAT_SENSE'}, '0603WAF4703T5E', 'C23178', '')
part('R5', R, R0603, '56k 1%', 12.6, 16.0, 0, {'1': 'VBAT_SENSE', '2': 'GND'}, '0603WAF5602T5E', 'C23206', '')
part('C9', C, C0603, '100nF/50V', 12.6, 17.7, 0, {'1': 'VBAT_SENSE', '2': 'GND'}, 'CC0603KRX7R9BB104', 'C14663', '')
# --- microSD with switched supply
part('J2', 'Connector_Card', 'microSD_HC_Hirose_DM3AT-SF-PEJM5', 'microSD', W - 8.725, 8.2, 90,
     {'1': 'SD_DAT2', '2': 'SD_CS', '3': 'SD_MOSI', '4': 'SD_VDD', '5': 'SD_CLK', '6': 'GND', '7': 'SD_MISO',
      '8': 'SD_DAT1', '11': 'GND'},
     'DM3AT-SF-PEJM5', 'C114218', 'microSD Push-Push')
part('Q1', 'Package_TO_SOT_SMD', 'SOT-23', 'AO3401A', 31.5, 33.6, 0, {'1': 'SD_GATE', '2': '+3V3', '3': 'SD_VDD'},
     'AO3401A', 'C15127', 'P-MOSFET, SD-Versorgung schalten')
part('R6', R, R0603, '1M', 28.6, 33.6, 90, {'1': '+3V3', '2': 'SD_GATE'}, '0603WAF1004T5E', 'C22935', '')
part('C10', C, C0603, '100nF/50V', 27.0, 33.6, 90, {'1': '+3V3', '2': 'SD_GATE'}, 'CC0603KRX7R9BB104', 'C14663', 'Soft-Start')
part('R7', R, R0603, '47k', 24.6, 34.6, 0, {'1': 'SD_EN', '2': 'SD_GATE'}, '0603WAF4702T5E', 'C25819', '')
part('C11', C, C0805, '10uF/25V', 19.4, 13.0, 0, {'1': 'GND', '2': 'SD_VDD'}, 'CL21A106KAYNNNE', 'C15850', '')
part('C12', C, C0603, '100nF/50V', 22.3, 12.5, 90, {'1': 'GND', '2': 'SD_VDD'}, 'CC0603KRX7R9BB104', 'C14663', '')
# unused SD data lines get pull-ups to the switched rail; CS/MOSI/MISO use the ESP32's internal pull-ups
part('R11', R, R0603, '47k', 20.9, 13.1, 0, {'1': 'SD_VDD', '2': 'SD_DAT1'}, '0603WAF4702T5E', 'C25819', 'Pull-up DAT1')
part('R12', R, R0603, '47k', 20.9, 5.4, 0, {'1': 'SD_VDD', '2': 'SD_DAT2'}, '0603WAF4702T5E', 'C25819', 'Pull-up DAT2')

# final placement of the connector-side parts (kept clear of the B-side OBD pads so vias can drop there)
for ref, (x, y, rot, pins) in {
        'F1': (10.0, 4.5, 90, None), 'D5': (2.3, 5.0, 90, None), 'D1': (3.0, 10.6, 0, None),
        'U2': (11.0, 14.65, 90, None), 'D4': (9.6, 9.15, 180, None),
        'R4': (5.6, 12.6, 0, None), 'R5': (5.6, 14.2, 0, {'1': 'GND', '2': 'VBAT_SENSE'}),
        'C9': (5.6, 15.8, 0, {'1': 'GND', '2': 'VBAT_SENSE'}),
        'C7': (14.8, 16.5, 90, {'1': '+5V', '2': 'GND'}), 'C8': (14.8, 12.0, 90, {'1': 'GND', '2': '+3V3'}),
        'C11': (19.8, 9.5, 90, {'1': 'GND', '2': 'SD_VDD'}), 'C12': (21.6, 9.5, 90, {'1': 'GND', '2': 'SD_VDD'})}.items():
    P[ref].update(x=x, y=y, rot=rot)
    if pins: P[ref]['pins'] = pins

# ESP32-C5-Zero pin -> net (H1 numbering of the Waveshare schematic)
ZERO = {1: ('5V', 'VBUS'), 2: ('GND', 'GND'), 3: ('3V3', '+3V3'), 4: ('GP0', 'CAN_STB'), 5: ('GP1', 'VBAT_SENSE'),
        6: ('GP2', None), 7: ('GP3', 'SD_EN'), 8: ('GP4', 'CAN_RX'), 9: ('GP5', 'CAN_TX'),
        10: ('GP6', None), 11: ('GP7', 'SD_MOSI'), 12: ('GP8', 'SD_CLK'), 13: ('GP9', 'SD_MISO'),
        14: ('GP10', 'SD_CS'), 15: ('USB_P', None), 16: ('USB_N', None), 17: ('RX', None), 18: ('TX', None)}
# OBD (J1962) solder-tail pads: pin -> (net, layer).  Seen from F (physical bottom) pin 1 is on the right.
OBD = {16: ('VBAT', 'F'), 14: ('CANL', 'F'), 4: ('GND', 'B'), 5: ('GND', 'B'), 6: ('CANH', 'B')}
def obd_x(pin):
    col = pin if pin <= 8 else pin - 8
    return CX - (col - 4.5) * 4.0

POWER = ['VBAT', 'VBAT_F', 'VIN', 'SW', '+5V', 'VBUS', '+3V3', 'SD_VDD', 'GND']

# --------------------------------------------------------------------------- board
def mm(x, y): return VECTOR2I(FromMM(x), FromMM(y))

def build():
    b = pcbnew.BOARD()
    nets = {}
    def net(name):
        if name not in nets:
            n = pcbnew.NETINFO_ITEM(b, name); b.Add(n); nets[name] = n
        return nets[name]

    # outline (L-shape: the cut-out keeps the Zero's antenna end free of FR4/copper)
    pts = [(0, 0), (W, 0), (W, H), (NOTCH_X, H), (NOTCH_X, BAR), (0, BAR)]
    for i in range(len(pts)):
        s = pcbnew.PCB_SHAPE(b); s.SetShape(pcbnew.SHAPE_T_SEGMENT)
        s.SetStart(mm(*pts[i])); s.SetEnd(mm(*pts[(i + 1) % len(pts)]))
        s.SetLayer(pcbnew.Edge_Cuts); s.SetWidth(FromMM(0.1)); b.Add(s)

    # library parts
    for ref, p in P.items():
        fp = pcbnew.FootprintLoad(LIB + p['lib'] + '.pretty', p['fp'])
        fp.SetReference(ref); fp.SetValue(p['val'])
        fp.SetPosition(mm(p['x'], p['y'])); fp.SetOrientationDegrees(p['rot'])
        fp.Reference().SetVisible(False); fp.Value().SetVisible(False)
        b.Add(fp)
        for pad in fp.Pads():
            n = p['pins'].get(pad.GetNumber())
            if n: pad.SetNet(net(n))

    def text(fp, s, x, y, layer, size=0.8, rot=0):
        t = pcbnew.FP_TEXT(fp); t.SetText(s); t.SetPosition(mm(x, y)); t.SetPos0(mm(x, y)); t.SetLayer(layer)
        t.SetTextSize(VECTOR2I(FromMM(size), FromMM(size))); t.SetTextThickness(FromMM(size * 0.15))
        t.SetTextAngleDegrees(rot)
        if layer in (pcbnew.B_SilkS, pcbnew.B_Fab): t.SetMirrored(True)
        fp.Add(t)

    def line(fp, x1, y1, x2, y2, layer, w=0.12):
        s = pcbnew.FP_SHAPE(fp); s.SetShape(pcbnew.SHAPE_T_SEGMENT)
        s.SetStart(mm(x1, y1)); s.SetEnd(mm(x2, y2)); s.SetStart0(mm(x1, y1)); s.SetEnd0(mm(x2, y2)); s.SetLayer(layer); s.SetWidth(FromMM(w)); fp.Add(s)

    # --- M1: ESP32-C5-Zero (castellated or pin-header mounting, sits on B side)
    m = pcbnew.FOOTPRINT(b); m.SetReference('M1'); m.SetValue('ESP32-C5-Zero')
    m.SetPosition(mm(0, 0)); m.SetAttributes(pcbnew.FP_THROUGH_HOLE | pcbnew.FP_EXCLUDE_FROM_POS_FILES)
    m.Reference().SetVisible(False); m.Value().SetVisible(False)
    b.Add(m)
    for pin, (label, n) in ZERO.items():
        rowB = pin <= 9
        x = Z_X[pin - 1] if rowB else Z_X[18 - pin]
        y = Z_ROW_B if rowB else Z_ROW_A
        pad = pcbnew.PAD(m); pad.SetNumber(str(pin)); pad.SetAttribute(pcbnew.PAD_ATTRIB_PTH)
        pad.SetShape(pcbnew.PAD_SHAPE_RECT if pin == 1 else pcbnew.PAD_SHAPE_OVAL)
        pad.SetSize(VECTOR2I(FromMM(1.6), FromMM(2.9))); pad.SetDrillSize(VECTOR2I(FromMM(1.0), FromMM(1.0)))
        pad.SetOffset(VECTOR2I(0, FromMM(0.45 if rowB else -0.45)))     # copper reaches past the module edge
        pad.SetLayerSet(pad.PTHMask()); pad.SetPinFunction(label)
        m.Add(pad); pad.SetPosition(mm(x, y)); pad.SetPos0(mm(x, y))
        if n: pad.SetNet(net(n))
        text(m, label, x, y + (-2.6 if rowB else 2.6), pcbnew.B_SilkS, 0.8, 90)
    x0, x1, y0, y1 = W - 28, W, Z_Y0, Z_Y0 + 18
    for a in [(NOTCH_X + 0.4, y0 - 0.2, x1 - 0.4, y0 - 0.2), (x1 - 0.4, y0 - 0.2, x1 - 0.4, y0 + 4.2), (x1 - 0.4, y1 - 4.2, x1 - 0.4, y1 - 0.5)]:
        line(m, *a, pcbnew.B_SilkS)
    for a in [(x0, y0, x1, y0), (x1, y0, x1, y1), (x1, y1, x0, y1), (x0, y1, x0, y0)]:
        line(m, *a, pcbnew.B_Fab, 0.1)
        line(m, *a, pcbnew.B_CrtYd, 0.05)
    text(m, '< USB', W - 5.5, Z_Y0 + 9, pcbnew.B_SilkS, 1.0)
    text(m, 'ESP32-C5-Zero', W - 15, Z_Y0 + 11.5, pcbnew.B_SilkS, 1.0)
    text(m, 'ANT >', NOTCH_X + 3.4, Z_Y0 + 9, pcbnew.B_SilkS, 0.8)

    # --- J1: OBD-II solder-tail pads
    j = pcbnew.FOOTPRINT(b); j.SetReference('J1'); j.SetValue('OBD2 J1962M')
    j.SetPosition(mm(0, 0)); j.SetAttributes(pcbnew.FP_EXCLUDE_FROM_POS_FILES)
    j.Reference().SetVisible(False); j.Value().SetVisible(False)
    b.Add(j)
    lbl = {16: '16 +12V', 14: '14 CAN-L', 4: '4 GND', 5: '5 GND', 6: '6 CAN-H'}
    for pin, (n, side) in OBD.items():
        pad = pcbnew.PAD(j); pad.SetNumber(str(pin)); pad.SetAttribute(pcbnew.PAD_ATTRIB_SMD)
        pad.SetShape(pcbnew.PAD_SHAPE_RECT); pad.SetSize(VECTOR2I(FromMM(2.6), FromMM(7.0)))
        ls = pcbnew.LSET()
        for l in ((pcbnew.F_Cu, pcbnew.F_Mask) if side == 'F' else (pcbnew.B_Cu, pcbnew.B_Mask)): ls.AddLayer(l)
        pad.SetLayerSet(ls); j.Add(pad); pad.SetZoneConnection(pcbnew.ZONE_CONNECTION_THERMAL); pad.SetPosition(mm(obd_x(pin), 5.0)); pad.SetPos0(mm(obd_x(pin), 5.0)); pad.SetNet(net(n))
        text(j, lbl[pin], obd_x(pin), 11.6, pcbnew.B_SilkS if side == 'B' else pcbnew.F_Fab, 0.8, 90)
    # silkscreen ticks for all 16 tail positions help when aligning the plug
    for pin in range(1, 17):
        lay = pcbnew.B_SilkS if pin <= 8 else pcbnew.F_SilkS
        if pin not in OBD and lay == pcbnew.B_SilkS: line(j, obd_x(pin), 0.5, obd_x(pin), 1.6, lay, 0.2)

    # board texts
    for s, x, y, lay, size in [('OBD2-Logger C5 v1.0', 8.0, 18.0, pcbnew.B_SilkS, 0.9),
                               ('OBD pins 1-8 side', 8.0, 16.4, pcbnew.B_SilkS, 0.8)]:
        t = pcbnew.PCB_TEXT(b); t.SetText(s); t.SetPosition(mm(x, y)); t.SetLayer(lay)
        t.SetTextSize(VECTOR2I(FromMM(size), FromMM(size))); t.SetTextThickness(FromMM(size * 0.15))
        if lay == pcbnew.B_SilkS: t.SetMirrored(True)
        if s == 'row 9-16': t.SetTextAngleDegrees(90)
        b.Add(t)

    ds = b.GetDesignSettings()
    ds.m_MinClearance = FromMM(0.15); ds.m_TrackMinWidth = FromMM(0.15)
    ds.m_ViasMinSize = FromMM(0.5); ds.m_MinThroughDrill = FromMM(0.3)
    ds.m_CopperEdgeClearance = FromMM(0.3)
    return b

def nets_all(b):
    return [n for n in (str(x) for x in b.GetNetsByName().keys()) if n]

def write_project(path):
    base = dict(bus_width=12, diff_pair_gap=0.25, diff_pair_via_gap=0.25, diff_pair_width=0.2, line_style=0,
                microvia_diameter=0.3, microvia_drill=0.1, pcb_color='rgba(0, 0, 0, 0.000)',
                schematic_color='rgba(0, 0, 0, 0.000)', wire_width=6)
    classes = [dict(base, name='Default', clearance=0.15, track_width=0.2, via_diameter=0.6, via_drill=0.3),
               dict(base, name='Power', clearance=0.15, track_width=0.4, via_diameter=0.8, via_drill=0.4)]
    pro = {'board': {'design_settings': {'rules': {'min_clearance': 0.15, 'min_track_width': 0.15,
                                                   'min_via_diameter': 0.5, 'min_through_hole_diameter': 0.3,
                                                   'min_copper_edge_clearance': 0.3, 'min_hole_clearance': 0.25,
                                                   'min_hole_to_hole': 0.25, 'min_via_annular_width': 0.1,
                                                   'min_silk_clearance': 0.0, 'solder_mask_to_copper_clearance': 0.0}}},
           'meta': {'filename': path.split('/')[-1], 'version': 1},
           'net_settings': {'classes': classes, 'meta': {'version': 3},
                            'netclass_patterns': [{'netclass': 'Power', 'pattern': n} for n in POWER]}}
    json.dump(pro, open(path, 'w'), indent=2)

if __name__ == '__main__':
    write_project(OUT + '.kicad_pro')
    b = build()
    pcbnew.SaveBoard(OUT + '.kicad_pcb', b)
    b = pcbnew.LoadBoard(OUT + '.kicad_pcb')            # reload so the project net classes apply
    b.BuildConnectivity()
    print('saved', OUT + '.kicad_pcb', 'footprints:', len(b.GetFootprints()), 'nets:', b.GetNetCount())
