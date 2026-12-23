"""OBD2 logger carrier board v1.1 for the Waveshare ESP32-C5-Zero -- board generator (KiCad 10 pcbnew API).

Hand-solderable revision of 1_pcb_v1: every SMD part is stocked by Reichelt, same outline, same ESP32 pins.
Stage 1 (this file): footprints + nets + outline.  Stage 2 (route_pcb.py): routing, GND pours, DRC.

F.Cu = component side = physical BOTTOM of the dongle (OBD pins 9..16).  B.Cu = side of the ESP32-C5-Zero
(OBD pins 1..8).  Connector edge is y = 0.
"""
import json, math, os
import pcbnew
from pcbnew import FromMM, ToMM, VECTOR2I

LIB = os.environ.get('KICAD_FOOTPRINTS', r'C:/Program Files/KiCad/10.0/share/kicad/footprints') + '/'
NAME = 'obd2logger_v1_1'
W, H, BAR, NOTCH_X = 40.0, 40.0, 19.0, 16.6
OUTLINE = [(0, 0), (W, 0), (W, H), (NOTCH_X, H), (NOTCH_X, BAR), (0, BAR)]
CX = W / 2
# ESP32-C5-Zero: 28 x 18 mm, USB edge flush with board edge x = W
Z_Y0 = BAR + 2.0
Z_ROW_A = Z_Y0 + 1.38                  # TX row   (pins 18..10)
Z_ROW_B = Z_Y0 + 18.0 - 1.38           # 5V row   (pins 1..9)
Z_X = [W - 1.59 - 2.54 * k for k in range(9)]

P = {}
# test pads (F side): net, label, x, y
TEST = [('VIN', '12V', 17.9, 15.6), ('+5V', '5V', 17.9, 13.0), ('+3V3', '3V3', 17.9, 10.4), ('GND', 'GND', 17.9, 7.8)]
def part(ref, lib, fp, val, x, y, rot, pins, mpn, order, desc=''):
    """order = Reichelt article"""
    P[ref] = dict(lib=lib, fp=fp, val=val, x=x, y=y, rot=rot, pins=pins, mpn=mpn, order=order, desc=desc)
def res(ref, val, x, y, rot, a, b, order, desc=''):
    part(ref, 'Resistor_SMD', 'R_0805_2012Metric', val, x, y, rot, {'1': a, '2': b}, '0805 1 %', order, desc)
def cap(ref, val, x, y, rot, a, b, desc=''):
    size, mpn, order = CAPS[val]
    part(ref, 'Capacitor_SMD', size, val, x, y, rot, {'1': a, '2': b}, mpn, order, desc)
C0805, C1206 = 'C_0805_2012Metric', 'C_1206_3216Metric'
CAPS = {'4.7uF/50V': (C1206, '12065C475K4Z2A (X7R)', '12065C475K4Z2A'),
        '22uF/10V': (C1206, 'GRM31CR71A226KE15L (X7R)', 'X7R-G1206 22/10'),
        '100nF/50V': (C0805, 'X7R 0805', 'X7R-G0805 100N'),
        '22nF/50V': (C0805, 'X7R 0805', 'X7R-G0805 22N'),
        '100pF/50V': (C0805, 'NP0 0805', 'NPO-G0805 100P')}
def schottky(ref, x, y, rot, k, a, desc):
    part(ref, 'Diode_SMD', 'D_SMA', 'SK26A', x, y, rot, {'1': k, '2': a}, 'SK26A / SS26 (60 V, 2 A, SMA)', 'SK 26A SMD', desc)

# --- input protection
part('F1', 'Fuse', 'Fuse_1812_4532Metric', 'PTC 0.5A/60V', 10.0, 4.5, 270, {'1': 'VBAT', '2': 'VBAT_F'},
     'SMD1812P050TF/60', 'SMD1812P050TF60', 'resettable fuse')
part('D5', 'Diode_SMD', 'D_SMB', 'SMBJ26A', 2.3, 5.0, 90, {'1': 'VBAT_F', '2': 'GND'},
     'SMBJ26A', 'P6SMB 26A SMD', 'TVS, clamps at 42 V')
schottky('D1', 4.0, 10.6, 180, 'VIN', 'VBAT_F', 'reverse polarity protection')
# --- buck 12 V -> 5.16 V (0.8 V x (1 + 180/33)), 538 kHz
part('U1', 'Package_SO', 'TI_SO-PowerPAD-8', 'TPS54560', 23.85, 29.8, 0,
     {'1': 'BOOT', '2': 'VIN', '4': 'RT', '5': 'FB', '6': 'COMP', '7': 'GND', '8': 'SW', '9': 'GND'},
     'TPS54560DDA', 'TPS 54560 DDA', 'buck 4.5-60 V, Iq 146 uA; EN left open = on')
cap('C1', '4.7uF/50V', 18.4, 29.6, 270, 'VIN', 'GND', 'buck input')
cap('C2', '4.7uF/50V', 19.0, 25.2, 0, 'VIN', 'GND', 'buck input')
cap('C4', '100nF/50V', 29.7, 25.5, 270, 'SW', 'BOOT', 'bootstrap')
schottky('D2', 25.05, 25.2, 180, 'SW', 'GND', 'freewheel diode')
part('L1', 'local', 'L_Fastron_242418FPS', '22uH', 34.0, 29.6, 0, {'1': 'SW', '2': '+5V'},
     '242418FPS-220M-01', 'L-242418FPS 22µ', '22 uH, 1.9 A, shielded')
cap('C5', '22uF/10V', 38.6, 29.6, 270, '+5V', 'GND', 'buck output')
cap('C6', '22uF/10V', 30.0, 34.62, 180, '+5V', 'GND', 'buck output')
cap('C3', '22uF/10V', 37.5, 25.05, 0, '+5V', 'GND', 'buck output')
res('R8', '180k', 17.75, 34.57, 270, 'RT', 'GND', 'SMD-0805 180K', '538 kHz')
res('R3', '33k', 20.0, 34.57, 270, 'FB', 'GND', 'SMD-0805 33,0K', 'FB lower')
res('R2', '180k', 22.25, 34.57, 270, 'FB', '+5V', 'SMD-0805 180K', 'FB upper')
res('R9', '4.7k', 24.5, 34.57, 270, 'COMP', 'CC', 'SMD-0805 4,70K', 'loop compensation')
cap('C13', '22nF/50V', 26.6, 34.57, 270, 'GND', 'CC', 'loop compensation')
cap('C14', '100pF/50V', 29.4, 31.2, 270, 'COMP', 'GND', 'loop compensation')
schottky('D3', 35.9, 34.72, 180, 'VBUS', '+5V', 'decouples buck and USB')
# --- CAN
part('U2', 'Package_SO', 'SOIC-8_3.9x4.9mm_P1.27mm', 'TJA1042T/3', 11.0, 14.65, 90,
     {'1': 'CAN_TX', '2': 'GND', '3': '+5V', '4': 'CAN_RX', '5': '+3V3', '6': 'CANL', '7': 'CANH', '8': 'CAN_STB'},
     'TJA1042T/3', 'TJA1042T/3', 'CAN transceiver, VIO 3.3 V, standby with bus wake')
cap('C7', '100nF/50V', 15.3, 16.2, 90, '+5V', 'GND', 'U2 VCC')
cap('C8', '100nF/50V', 15.3, 11.4, 90, 'GND', '+3V3', 'U2 VIO')
part('D4', 'Package_TO_SOT_SMD', 'SOT-23', 'PESD1CAN', 10.3, 9.15, 180, {'1': 'CANH', '2': 'CANL', '3': 'GND'},
     'PESD1CAN,215', 'PESD 1CAN', 'CAN ESD protection')
# --- battery voltage sense
res('R4', '470k', 4.5, 13.4, 0, 'VBAT_F', 'VBAT_SENSE', 'SMD-0805 470K', 'divider')
res('R5', '56k', 4.5, 15.5, 0, 'GND', 'VBAT_SENSE', 'SMD-0805 56,0K', 'divider')
cap('C9', '100nF/50V', 4.5, 17.6, 0, 'GND', 'VBAT_SENSE', 'divider')
# --- microSD with switched supply
part('J2', 'local', 'microSD_Molex_503398-1892', 'microSD', 32.475, 7.37, 270,
     {'1': 'SD_DAT2', '2': 'SD_CS', '3': 'SD_MOSI', '4': 'SD_VDD', '5': 'SD_CLK', '6': 'GND', '7': 'SD_MISO',
      '8': 'SD_DAT1', '11': 'GND'}, '503398-1892', 'MOLEX 5033981892', 'microSD push-push')
part('Q1', 'Package_TO_SOT_SMD', 'SOT-23', 'IRLML6402', 29.0, 17.2, 0, {'1': 'SD_GATE', '2': '+3V3', '3': 'SD_VDD'},
     'IRLML6402PBF', 'IRLML 6402', 'switches the card supply')
res('R6', '1M', 23.2, 4.2, 90, '+3V3', 'SD_GATE', 'SMD-0805 1,00M', 'gate pull-up')
cap('C10', '100nF/50V', 23.2, 7.9, 270, '+3V3', 'SD_GATE', 'soft start')
res('R7', '47k', 23.2, 11.6, 90, 'SD_EN', 'SD_GATE', 'VIS CRCW08 47K', 'soft start')
cap('C11', '4.7uF/50V', 33.6, 16.0, 0, 'SD_VDD', 'GND', 'card supply, small on purpose: inrush from the 3.3 V of the Zero')
cap('C12', '100nF/50V', 37.6, 16.0, 0, 'SD_VDD', 'GND', 'card supply')
res('R11', '47k', 37.6, 18.4, 180, 'SD_VDD', 'SD_DAT1', 'VIS CRCW08 47K', 'pull-up DAT1')
res('R12', '47k', 33.6, 18.4, 0, 'SD_VDD', 'SD_DAT2', 'VIS CRCW08 47K', 'pull-up DAT2')

# hand-laid copper of the converter and its input: (net, width, layer, points); 'V' = vias at these points
FIXED = [
    # the fused 12 V changes to B below the pad of OBD pin 16: nothing on F near its unfused tail that could bypass F1
    ('VBAT', 0.6, 'F', [(6.6, 2.4), (9.0, 2.4)]),
    ('VBAT_F', 0.6, 'F', [(9.0, 6.6), (9.0, 7.9)]), ('VBAT_F', 0.6, 'F', [(8.6, 7.9), (9.4, 7.9)]), ('VBAT_F', 0.6, 'V', [(8.6, 7.9), (9.4, 7.9), (2.0, 9.0), (3.0, 9.0)]),
    ('VBAT_F', 0.6, 'B', [(9.4, 7.9), (8.6, 7.9), (7.5, 9.0), (2.0, 9.0)]), ('VBAT_F', 0.6, 'F', [(2.0, 9.0), (3.0, 9.0)]), ('VBAT_F', 0.6, 'F', [(2.3, 7.2), (2.3, 10.6)]),
    ('VIN', 0.6, 'F', [(6.0, 10.6), (8.0, 10.6)]), ('VIN', 0.6, 'V', [(7.9, 10.6), (7.9, 11.5)]), ('VIN', 0.6, 'F', [(7.9, 10.6), (7.9, 11.5)]),
    ('VIN', 0.6, 'B', [(7.9, 10.6), (7.9, 17.3), (8.6, 18.0), (17.9, 18.0), (19.4, 19.5)]), ('VIN', 0.5, 'B', [(19.4, 19.5), (19.4, 24.2)]),
    ('VIN', 0.6, 'B', [(19.4, 24.2), (19.0, 24.6), (19.0, 25.8)]),
    ('VIN', 0.6, 'V', [(19.0, 24.6), (19.0, 25.8), (17.9, 17.4)]), ('VIN', 0.6, 'B', [(17.9, 18.0), (17.9, 17.4)]), ('VIN', 0.6, 'F', [(17.9, 17.4), (17.9, 15.6)]),
    ('VIN', 0.6, 'F', [(19.0, 24.6), (19.0, 25.8)]), ('VIN', 0.6, 'F', [(19.0, 25.2), (17.5, 25.2), (17.5, 27.2), (18.4, 28.1), (18.9, 28.1), (20.0, 29.2), (21.1, 29.2)]),
    ('SW', 0.6, 'F', [(29.7, 24.5), (27.7, 24.5), (27.0, 25.2), (27.0, 27.9), (31.9, 27.9)]),
    ('BOOT', 0.3, 'F', [(21.1, 27.9), (21.1, 26.8)]), ('BOOT', 0.3, 'V', [(21.1, 26.8), (28.5, 26.8)]), ('BOOT', 0.3, 'B', [(21.1, 26.8), (28.5, 26.8)]),
    ('BOOT', 0.3, 'F', [(28.5, 26.8), (29.4, 26.8), (29.7, 26.5)]),
    ('RT', 0.2, 'F', [(21.1, 31.7), (20.2, 31.7), (19.5, 32.4), (18.1, 32.4), (17.8, 32.7), (17.8, 33.7)]),
    ('FB', 0.2, 'F', [(26.6, 31.7), (25.9, 31.7), (25.9, 32.2), (25.7, 32.4), (22.7, 32.4), (22.3, 32.8), (22.3, 33.7), (20.0, 33.7)]),
    ('COMP', 0.2, 'F', [(29.4, 30.4), (26.6, 30.4)]), ('COMP', 0.2, 'F', [(28.2, 30.4), (28.2, 32.5), (27.9, 32.8), (24.9, 32.8), (24.5, 33.2), (24.5, 33.7)]),
    ('CC', 0.2, 'F', [(24.5, 35.5), (26.8, 35.5)]),
    ('+5V', 0.6, 'F', [(36.0, 25.1), (36.0, 28.1), (38.6, 28.1)]), ('+5V', 0.6, 'F', [(36.0, 28.1), (36.0, 31.8), (34.2, 33.6), (34.2, 34.6), (31.7, 34.6)]),
    ('+5V', 0.2, 'F', [(31.7, 35.0), (31.7, 36.3), (22.3, 36.3), (22.3, 35.5)]),        # feedback senses at the output capacitor
    ('+3V3', 0.4, 'B', [(33.3, 37.0), (33.3, 27.5), (37.1, 23.7), (37.1, 19.8)]),
    ('GND', 0.5, 'F', [(35.9, 37.0), (35.9, 34.0)]), ('GND', 0.5, 'V', [(35.9, 34.0), (35.9, 35.0)]),
    # switched current loop C1/C2 - U1 - D2 closes on F: D2 anode sits next to the ground of C2 and U1
    ('GND', 0.4, 'F', [(26.6, 29.2), (24.3, 29.2)]), ('GND', 0.8, 'F', [(20.5, 25.2), (23.0, 25.2)]), ('GND', 1.0, 'F', [(23.0, 25.2), (23.0, 29.2)]),
    ('GND', 0.5, 'F', [(20.5, 25.2), (20.5, 23.9), (24.4, 23.9)]), ('GND', 0.5, 'V', [(20.5, 23.9), (21.9, 23.9), (23.2, 23.9), (24.4, 23.9)]),
    ('GND', 0.5, 'V', [(19.6, 30.4)]), ('GND', 0.5, 'F', [(19.6, 30.4), (18.9, 31.1)]), ('GND', 0.3, 'F', [(18.4, 31.1), (23.4, 31.1)]),
    # ground backbone on B: OBD pins 4/5 - converter, whatever the signal tracks cut out of the plane
    ('GND', 0.5, 'B', [(24.4, 23.9), (20.5, 23.9)]), ('GND', 0.5, 'B', [(21.9, 23.9), (21.9, 5.0), (18.0, 5.0)]),
    ('GND', 0.5, 'V', [(29.0, 33.1)]), ('GND', 0.5, 'F', [(29.0, 32.2), (29.0, 34.4)]),
    # the four slow signals from the upper half pass the converter side by side, right of U1, so the ground below U1 stays whole
    ('CAN_RX', 0.2, 'B', [(27.0, 19.7), (27.0, 23.3), (27.6, 23.9), (28.9, 23.9), (29.6, 24.6), (29.6, 33.6), (29.2, 34.0), (21.2, 34.0), (20.6, 34.6), (20.6, 37.0)]),
    ('SD_EN', 0.2, 'B', [(29.5, 19.7), (29.5, 23.2), (30.0, 23.7), (30.0, 33.9), (29.5, 34.4), (23.8, 34.4), (23.2, 35.0), (23.2, 37.0)]),
    ('VBAT_SENSE', 0.2, 'B', [(32.1, 19.7), (32.1, 23.7), (30.4, 25.4), (30.4, 34.4), (28.3, 36.5), (28.3, 37.0)]),
    ('CAN_STB', 0.2, 'B', [(34.6, 19.7), (34.6, 23.7), (30.8, 27.5), (30.8, 37.0)]),
    # short ground return Zero - card on F, between L1's pads and between the Zero pins 16 and 17
    ('GND', 0.5, 'V', [(34.0, 28.5), (34.0, 31.5)]), ('GND', 0.4, 'F', [(34.0, 31.5), (34.0, 24.5), (34.6, 23.9), (34.6, 19.9), (35.6, 18.9), (35.6, 16.5), (35.1, 16.0)]),
    # microSD shell
    ('GND', 0.5, 'V', [(35.1, 14.6), (21.9, 13.8)]), ('GND', 0.5, 'F', [(26.8, 13.8), (21.9, 13.8)]),
    ('GND', 0.5, 'F', [(35.1, 16.0), (35.1, 14.6), (35.9, 13.8), (38.5, 13.8), (38.5, 16.0)]),
]
# no signal tracks here: F below the converter IC, D2 and the inductor; B below the converter, its ground plane stays whole
KEEPOUT = [('F', (21.6, 23.7, 32.9, 28.8)), ('F', (21.9, 27.4, 25.8, 32.3)), ('F', (32.9, 26.4, 35.1, 32.8)), ('B', (19.6, 23.4, 29.6, 33.4))]
# the wide OBD tails are soldered by hand, lie on the board from its edge on and may overhang their pads:
# no foreign tracks or vias right beside or under them
KEEPOUT += [('B', (12.7, 0, 23.9, 1.5)), ('B', (15.3, 0, 16.7, 8.5)), ('B', (19.3, 0, 20.7, 8.5)), ('B', (23.3, 0, 23.9, 8.5)), ('B', (16.7, 8.5, 23.3, 9.0)),
            ('F', (12.1, 0, 15.9, 1.5)), ('F', (15.3, 0, 15.9, 8.5)), ('F', (12.7, 8.5, 15.3, 9.0)), ('F', (4.1, 0, 7.9, 1.5)), ('F', (4.1, 0, 4.7, 8.5))]
# no ground pour or ground vias under the tails that carry battery voltage or CAN, solder mask is no insulation
TAIL_VOID = [('F', (4.4, 0, 7.6, 1.5)), ('F', (4.4, 8.5, 7.6, 9.5)), ('F', (12.4, 0, 15.6, 1.5)), ('F', (12.4, 8.5, 15.6, 9.2)), ('B', (12.4, 0, 15.6, 1.5)), ('B', (12.4, 8.5, 15.6, 9.2))]
J2_VOID = (28.0, 1.6, 36.5, 13.2)          # no copper at all on F below the spring contacts of the card socket
THIN = ('R2-2', 'TP2-1', 'TP3-1')          # pads that carry no current: 0.2 mm is enough

# ESP32-C5-Zero pin -> net (H1 numbering of the Waveshare schematic); identical to v1, the firmware runs unchanged
ZERO = {1: ('5V', 'VBUS'), 2: ('GND', 'GND'), 3: ('3V3', '+3V3'), 4: ('GP0', 'CAN_STB'), 5: ('GP1', 'VBAT_SENSE'),
        6: ('GP2', None), 7: ('GP3', 'SD_EN'), 8: ('GP4', 'CAN_RX'), 9: ('GP5', 'CAN_TX'),
        10: ('GP6', None), 11: ('GP7', 'SD_MOSI'), 12: ('GP8', 'SD_CLK'), 13: ('GP9', 'SD_MISO'),
        14: ('GP10', 'SD_CS'), 15: ('USB_P', None), 16: ('USB_N', None), 17: ('RX', None), 18: ('TX', None)}
# OBD (J1962) solder-tail pads: pin -> (net, side)
OBD = {16: ('VBAT', 'F'), 14: ('CANL', 'F'), 4: ('GND', 'B'), 5: ('GND', 'B'), 6: ('CANH', 'B')}
def obd_x(pin): return CX - ((pin if pin <= 8 else pin - 8) - 4.5) * 4.0

WIDTH = {'VBAT': 0.6, 'VBAT_F': 0.6, 'VIN': 0.6, 'SW': 0.6, '+5V': 0.4, 'VBUS': 0.6, '+3V3': 0.4, 'SD_VDD': 0.4}
POWER = list(WIDTH) + ['GND']
# extra copper on F for the converter currents: net -> polygon
POURS = {'SW': [(25.8, 24.1), (30.3, 24.1), (30.3, 25.2), (28.4, 25.2), (28.4, 27.3), (32.9, 27.3), (32.9, 29.2), (31.0, 29.2), (31.0, 28.5), (25.8, 28.5)],
         'VIN': [(16.9, 23.9), (18.6, 23.9), (18.6, 27.0), (22.6, 28.6), (22.6, 29.7), (19.8, 29.7), (19.8, 29.0), (16.9, 29.0)],
         '+5V': [(35.1, 26.5), (35.1, 23.9), (37.0, 23.9), (37.0, 26.7), (39.6, 26.7), (39.6, 29.0), (37.1, 29.0), (37.1, 32.5), (35.0, 32.5), (35.0, 36.0), (30.9, 36.0), (30.9, 33.2), (35.0, 32.4)]}

# --------------------------------------------------------------------------- board
def mm(x, y): return VECTOR2I(FromMM(x), FromMM(y))

def seg(parent, x1, y1, x2, y2, layer, w=0.12):
    s = pcbnew.PCB_SHAPE(parent, pcbnew.SHAPE_T_SEGMENT)
    s.SetStart(mm(x1, y1)); s.SetEnd(mm(x2, y2)); s.SetLayer(layer); s.SetWidth(FromMM(w)); parent.Add(s)

def text(parent, s, x, y, layer, size=0.8, rot=0):
    t = pcbnew.PCB_TEXT(parent); t.SetText(s); t.SetLayer(layer)
    t.SetTextSize(VECTOR2I(FromMM(size), FromMM(size))); t.SetTextThickness(FromMM(size * 0.15))
    t.SetTextAngleDegrees(rot); t.SetPosition(mm(x, y))
    if layer in (pcbnew.B_SilkS, pcbnew.B_Fab): t.SetMirrored(True)
    parent.Add(t); return t

def smd(fp, num, x, y, w, h, side='F', paste=True):
    p = pcbnew.PAD(fp); p.SetNumber(num); p.SetAttribute(pcbnew.PAD_ATTRIB_SMD); p.SetFrontShape(pcbnew.PAD_SHAPE_RECT)
    p.SetSize(VECTOR2I(FromMM(w), FromMM(h))); ls = pcbnew.LSET()
    for l in ([pcbnew.F_Cu, pcbnew.F_Mask] + ([pcbnew.F_Paste] if paste else [])) if side == 'F' else [pcbnew.B_Cu, pcbnew.B_Mask]:
        ls.AddLayer(l)
    p.SetLayerSet(ls); p.SetPosition(mm(x, y)); fp.Add(p); return p

def rect(fp, x0, y0, x1, y1, layer, w):
    for a in [(x0, y0, x1, y0), (x1, y0, x1, y1), (x1, y1, x0, y1), (x0, y1, x0, y0)]: seg(fp, *a, layer, w)

def local_footprint(b, name):
    f = pcbnew.FOOTPRINT(b); f.SetFPID(pcbnew.LIB_ID('local', name)); f.SetAttributes(pcbnew.FP_SMD)
    if name == 'L_Fastron_242418FPS':              # Fastron data sheet: 2.0 x 5.7; 0.55 mm longer at both ends, there an iron reaches them
        for n, x in (('1', -2.1), ('2', 2.1)): smd(f, n, x, 0, 2.0, 6.8)
        rect(f, -3.1, -3.1, 3.1, 3.1, pcbnew.F_Fab, 0.1); rect(f, -3.3, -3.3, 3.3, 3.3, pcbnew.F_CrtYd, 0.05)
        for y in (-3.2, 3.2): seg(f, -0.8, y, 0.8, y, pcbnew.F_SilkS)
    elif name == 'microSD_Molex_503398-1892':
        # Pads agree across four published layouts (one: Raspberry Pi CM4 IO board).  The card enters at -y,
        # over the contact tails; its centre line is x = +0.83.  9/10 = card-detect switch, unused.
        for i in range(8): smd(f, str(i + 1), -2.38 + 1.1 * i, -5.625, 0.7, 1.1)
        for n, x, y, w, h in [('9', -4.17, 6.84, 0.9, 0.93), ('10', 0.095, 6.915, 1.05, 0.78), ('11', -6.48, 5.64, 0.7, 3.33),
                              ('11', -6.26, -5.61, 1.14, 1.83), ('11', 6.4, -5.125, 0.86, 2.8), ('11', 6.48, 5.64, 0.7, 3.33)]:
            smd(f, n, x, y, w, h)
        rect(f, -6.55, -7.025, 6.55, 7.025, pcbnew.F_Fab, 0.1); rect(f, -7.0, -7.2, 7.0, 7.5, pcbnew.F_CrtYd, 0.05)
        for x in (-6.7, 6.7): seg(f, x, -3.4, x, 3.7, pcbnew.F_SilkS)
        seg(f, 0.9, 7.15, 5.9, 7.15, pcbnew.F_SilkS)
    else: raise KeyError(name)
    return f

def ref_labels(b):
    """reference designators on the silkscreen, next to each part where nothing covers them"""
    def box(bb, m=0.0): return (ToMM(bb.GetLeft()) - m, ToMM(bb.GetTop()) - m, ToMM(bb.GetRight()) + m, ToMM(bb.GetBottom()) + m)
    pads = [box(p.GetBoundingBox(), 0.12) for f in b.GetFootprints() for p in f.Pads() if p.IsOnLayer(pcbnew.F_Mask)]
    raw = [(q[0] + 0.12, q[1] + 0.12, q[2] - 0.12, q[3] - 0.12) for q in pads]; body = {}
    for f in b.GetFootprints():
        bb = [box(s.GetBoundingBox()) for s in f.GraphicalItems() if s.GetLayer() == pcbnew.F_Fab and s.GetClass() == 'PCB_SHAPE']
        if bb: body[f.GetReference()] = (min(q[0] for q in bb), min(q[1] for q in bb), max(q[2] for q in bb), max(q[3] for q in bb))
    silk = [box(s.GetBoundingBox(), 0.05) for f in b.GetFootprints() for s in f.GraphicalItems() if s.GetLayer() == pcbnew.F_SilkS]
    ext = {}                                       # body plus pads
    for f in b.GetFootprints():
        q = [box(p.GetBoundingBox()) for p in f.Pads()] + ([body[f.GetReference()]] if f.GetReference() in body else [])
        if f.GetReference() in P: ext[f.GetReference()] = (min(v[0] for v in q), min(v[1] for v in q), max(v[2] for v in q), max(v[3] for v in q))
    gap = lambda a, q: math.hypot(max(q[0] - a[2], a[0] - q[2], 0), max(q[1] - a[3], a[1] - q[3], 0))
    used, missing = [], []
    hit = lambda a, q: a[0] < q[2] and q[0] < a[2] and a[1] < q[3] and q[1] < a[3]
    for f in sorted(b.GetFootprints(), key=lambda f: f.GetReference()):
        r = f.GetReference()
        if r not in P: continue
        x0, y0, x1, y1 = body[r]; pb = [box(p.GetBoundingBox()) for p in f.Pads()]
        X0, Y0, X1, Y1 = min([x0] + [q[0] for q in pb]), min([y0] + [q[1] for q in pb]), max([x1] + [q[2] for q in pb]), max([y1] + [q[3] for q in pb])
        best = None
        # last resort: small, between the part's own pads (readable until the part is soldered)
        for size, own in ((0.9, 0), (0.8, 0), (0.7, 0), (0.8, 1), (0.6, 1)):
            for rot in (0, 90):
                w, h = size * 0.95 * len(r), size * 1.15
                if rot: w, h = h, w
                for ix in range(int((X0 - w - 1) * 5), int((X1 + w + 1) * 5) + 1):
                    for iy in range(int((Y0 - h - 1) * 5), int((Y1 + h + 1) * 5) + 1):
                        x, y = ix / 5, iy / 5; a = (x - w / 2, y - h / 2, x + w / 2, y + h / 2)
                        if a[0] < 0.4 or a[1] < 0.4 or a[2] > W - 0.4 or a[3] > H - 0.4 or (a[0] < NOTCH_X + 0.4 and a[3] > BAR - 0.4): continue
                        if any(hit(a, q) for q in (pads if size > 0.6 else raw)) or any(hit(a, q) for k, q in body.items() if not (own and k == r)) or any(hit(a, q) for q in silk + used): continue
                        if any(gap(a, q) < gap(a, ext[r]) + 0.3 for k, q in ext.items() if k != r): continue     # would read as the neighbour's name
                        d = max(X0 - x, 0, x - X1) + max(Y0 - y, 0, y - Y1) + 0.15 * (abs(x - (X0 + X1) / 2) + abs(y - (Y0 + Y1) / 2)) + (0.2 if rot else 0)
                        if best is None or d < best[0]: best = (d, x, y, size, rot, a)
            if best and best[0] < 2.2: break
        if best is None: missing.append(r); continue
        _, x, y, size, rot, a = best; used.append(a)
        t = f.Reference(); t.SetLayer(pcbnew.F_SilkS); t.SetVisible(True); t.SetKeepUpright(False)
        t.SetTextSize(VECTOR2I(FromMM(size), FromMM(size))); t.SetTextThickness(FromMM(size * 0.15))
        t.SetTextAngleDegrees(rot); t.SetPosition(mm(x, y))
        t.SetHorizJustify(pcbnew.GR_TEXT_H_ALIGN_CENTER); t.SetVertJustify(pcbnew.GR_TEXT_V_ALIGN_CENTER)
    return missing

def build():
    b = pcbnew.BOARD(); nets = {}
    def net(name):
        if name not in nets: nets[name] = pcbnew.NETINFO_ITEM(b, name); b.Add(nets[name])
        return nets[name]
    for a, c in zip(OUTLINE, OUTLINE[1:] + OUTLINE[:1]): seg(b, *a, *c, pcbnew.Edge_Cuts, 0.1)

    for ref, p in P.items():
        fp = local_footprint(b, p['fp']) if p['lib'] == 'local' else pcbnew.FootprintLoad(LIB + p['lib'] + '.pretty', p['fp'])
        if ref == 'U1':                            # one big hole: the exposed pad can be soldered from the back with an iron
            fp.SetLocalClearance(FromMM(0.15))
            h = pcbnew.PAD(fp); h.SetNumber('9'); h.SetAttribute(pcbnew.PAD_ATTRIB_PTH); h.SetFrontShape(pcbnew.PAD_SHAPE_CIRCLE)
            h.SetSize(VECTOR2I(FromMM(2.4), FromMM(2.4))); h.SetDrillSize(VECTOR2I(FromMM(1.7), FromMM(1.7)))
            h.SetLayerSet(h.PTHMask()); h.SetPosition(mm(0, 0)); h.SetLocalZoneConnection(pcbnew.ZONE_CONNECTION_FULL); fp.Add(h)
        fp.SetReference(ref); fp.SetValue(p['val']); fp.Reference().SetVisible(False); fp.Value().SetVisible(False)
        b.Add(fp); fp.SetPosition(mm(p['x'], p['y'])); fp.SetOrientationDegrees(p['rot'])
        for pad in fp.Pads():
            n = p['pins'].get(pad.GetNumber())
            if n: pad.SetNet(net(n))

    def hand_part(ref, value, attr):
        f = pcbnew.FOOTPRINT(b); f.SetFPID(pcbnew.LIB_ID('local', value.replace(' ', '_'))); f.SetReference(ref); f.SetValue(value)
        f.SetAttributes(attr); f.Reference().SetVisible(False); f.Value().SetVisible(False); b.Add(f); return f

    # --- M1: ESP32-C5-Zero, on the B side (castellated or on pin headers)
    m = hand_part('M1', 'ESP32-C5-Zero', pcbnew.FP_THROUGH_HOLE | pcbnew.FP_EXCLUDE_FROM_POS_FILES)
    for pin, (label, n) in ZERO.items():
        rowB = pin <= 9; x = Z_X[pin - 1] if rowB else Z_X[18 - pin]; y = Z_ROW_B if rowB else Z_ROW_A
        pad = pcbnew.PAD(m); pad.SetNumber(str(pin)); pad.SetAttribute(pcbnew.PAD_ATTRIB_PTH)
        pad.SetFrontShape(pcbnew.PAD_SHAPE_RECT if pin == 1 else pcbnew.PAD_SHAPE_OVAL)
        pad.SetSize(VECTOR2I(FromMM(1.6), FromMM(2.9))); pad.SetDrillSize(VECTOR2I(FromMM(1.0), FromMM(1.0)))
        pad.SetOffset(VECTOR2I(0, FromMM(0.45 if rowB else -0.45)))     # copper reaches past the module edge
        pad.SetLayerSet(pad.PTHMask()); pad.SetPinFunction(label); pad.SetPosition(mm(x, y)); m.Add(pad)
        if n: pad.SetNet(net(n))
        if pin == 2: pad.SetLocalZoneConnection(pcbnew.ZONE_CONNECTION_NONE)     # tied to the plane by hand-laid copper
        text(m, label, x, y + (-2.9 if rowB else 2.9), pcbnew.B_SilkS, 0.8, 90)
    x0, x1, y0, y1 = W - 28, W, Z_Y0, Z_Y0 + 18
    rect(m, x0, y0, x1, y1, pcbnew.B_Fab, 0.1)
    text(m, '< USB', W - 5.5, Z_Y0 + 9, pcbnew.B_SilkS, 1.0)
    text(m, 'ESP32-C5-Zero', W - 10.5, Z_Y0 + 11.5, pcbnew.B_SilkS, 1.0)

    # --- J1: OBD-II solder-tail pads
    j = hand_part('J1', 'OBD2 J1962M', pcbnew.FP_EXCLUDE_FROM_POS_FILES)
    lbl = {16: '16 +12V', 14: '14 CAN-L', 4: '4 GND', 5: '5 GND', 6: '6 CAN-H'}
    for pin, (n, side) in OBD.items():
        pad = smd(j, str(pin), obd_x(pin), 5.0, 2.6, 7.0, side, paste=False)
        pad.SetLocalZoneConnection(pcbnew.ZONE_CONNECTION_THERMAL); pad.SetNet(net(n))
        if side == 'B': text(j, lbl[pin], obd_x(pin), 11.6, pcbnew.B_SilkS, 0.8, 90)
    text(j, '16', obd_x(16), 0.8, pcbnew.F_SilkS, 0.8); text(j, '14', obd_x(14), 0.8, pcbnew.F_SilkS, 0.8)
    for pin in range(1, 9):
        if pin not in OBD: seg(j, obd_x(pin), 0.5, obd_x(pin), 1.6, pcbnew.B_SilkS, 0.2)
    text(b, 'OBD2-Logger C5 v1.1', 8.0, 17.6, pcbnew.B_SilkS, 0.9); text(b, 'OBD pins 1-8 side', 8.0, 16.0, pcbnew.B_SilkS, 0.8)
    for i, (n, label, x, y) in enumerate(TEST, 1):
        t = hand_part('TP%d' % i, label, pcbnew.FP_EXCLUDE_FROM_POS_FILES | pcbnew.FP_EXCLUDE_FROM_BOM)
        smd(t, '1', x, y, 1.5, 1.5, paste=False).SetNet(net(n)); text(t, label, x + 2.3, y, pcbnew.F_SilkS, 0.8)
    for name, side, (x0, y0, x1, y1) in [('J2 contacts', 'F', J2_VOID)] + [('OBD tail', l, r) for l, r in TAIL_VOID]:
        z = pcbnew.ZONE(b); z.SetIsRuleArea(True); z.SetLayer(pcbnew.F_Cu if side == 'F' else pcbnew.B_Cu); z.SetZoneName(name); sock = name == 'J2 contacts'
        z.SetDoNotAllowTracks(sock); z.SetDoNotAllowVias(sock); z.SetDoNotAllowZoneFills(True); z.SetDoNotAllowPads(False); z.SetDoNotAllowFootprints(False)
        o = z.Outline(); o.NewOutline()
        for x, y in ((x0, y0), (x1, y0), (x1, y1), (x0, y1)): o.Append(FromMM(x), FromMM(y))
        b.Add(z)
    miss = ref_labels(b)
    if miss: print('no silkscreen room for', miss)

    ds = b.GetDesignSettings()
    ds.m_MinClearance = FromMM(0.15); ds.m_TrackMinWidth = FromMM(0.15); ds.m_ViasMinSize = FromMM(0.5)
    ds.m_MinThroughDrill = FromMM(0.3); ds.m_CopperEdgeClearance = FromMM(0.3)
    return b

def write_project(path):
    base = dict(bus_width=12, diff_pair_gap=0.25, diff_pair_via_gap=0.25, diff_pair_width=0.2, line_style=0,
                microvia_diameter=0.3, microvia_drill=0.1, pcb_color='rgba(0, 0, 0, 0.000)',
                schematic_color='rgba(0, 0, 0, 0.000)', wire_width=6)
    classes = [dict(base, name='Default', clearance=0.15, track_width=0.2, via_diameter=0.6, via_drill=0.3),
               dict(base, name='Power', clearance=0.15, track_width=0.6, via_diameter=0.8, via_drill=0.4)]
    rules = {'min_clearance': 0.15, 'min_track_width': 0.15, 'min_via_diameter': 0.5, 'min_through_hole_diameter': 0.3,
             'min_copper_edge_clearance': 0.3, 'min_hole_clearance': 0.2, 'min_hole_to_hole': 0.25, 'min_via_annular_width': 0.1,
             'min_silk_clearance': 0.0, 'min_text_height': 0.6, 'min_text_thickness': 0.08, 'solder_mask_to_copper_clearance': 0.0}
    json.dump({'board': {'design_settings': {'rules': rules}}, 'meta': {'filename': os.path.basename(path), 'version': 1},
               'net_settings': {'classes': classes, 'meta': {'version': 3},
                                'netclass_patterns': [{'netclass': 'Power', 'pattern': n} for n in POWER]}}, open(path, 'w'), indent=2)

if __name__ == '__main__':
    write_project(NAME + '.kicad_pro')
    pcbnew.SaveBoard(NAME + '.kicad_pcb', build())
