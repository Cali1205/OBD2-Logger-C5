#!/usr/bin/python3
"""OBD2 logger v2 (ESP32-C5-Zero + optional GNSS + optional LTE-M/eSIM) -- board generator, KiCad 7 pcbnew API.

One PCB, four assembly variants (see VARIANT / variant_refs()):  base | gps | lte | full

Stage 1 (this file):    footprints + nets + outline  ->  obd2logger_v2.kicad_pcb (unrouted)
Stage 2 (route_pcb.py): routing, GND planes, DRC

4 layers:  F.Cu signal | In1.Cu GND plane | In2.Cu signal/power | B.Cu signal
KiCad F.Cu = physical BOTTOM of the dongle (OBD pin row 9..16): CAN, protection, microSD, LTE modem, SIM.
KiCad B.Cu = physical TOP (OBD pin row 1..8): ESP32-C5-Zero (soldered flat by its castellations),
             both buck converters, GNSS module.
Connector edge is y = 0.
"""
import json, sys
import pcbnew
from pcbnew import FromMM, VECTOR2I

LIB = '/usr/share/kicad/footprints/'
OUT = sys.argv[1] if len(sys.argv) > 1 else 'obd2logger_v2'

W, H, BAR, NOTCH_X = 40.0, 45.5, 19.0, 16.6
CX = W / 2
Z_Y0 = BAR + 2.0                       # Zero module edge towards connector
Z_ROW_A = Z_Y0 + 1.38                  # TX row   (pins 18..10)
Z_ROW_B = Z_Y0 + 18.0 - 1.38           # 5V row   (pins 1..9)
Z_X = [W - 1.59 - 2.54 * k for k in range(9)]
MX, MY = 30.5, 30.0                    # LTE modem centre (F side, under the Zero)

P = {}
def part(ref, lib, fp, val, x, y, rot, pins, mpn='', lcsc='', desc='', side='F', var='base'):
    P[ref] = dict(lib=lib, fp=fp, val=val, x=x, y=y, rot=rot, pins=pins, mpn=mpn, lcsc=lcsc, desc=desc, side=side, var=var)

R, C = 'Resistor_SMD', 'Capacitor_SMD'
R0603, C0603, C0805, C1206 = 'R_0603_1608Metric', 'C_0603_1608Metric', 'C_0805_2012Metric', 'C_1206_3216Metric'
R0402, C0402 = 'R_0402_1005Metric', 'C_0402_1005Metric'
SOT23, TSOT6, SMA = 'SOT-23', 'TSOT-23-6', 'D_SMA'
TO = 'Package_TO_SOT_SMD'

# ------------------------------------------------------------------ base: input protection (F, bar left)
part('F1', 'Fuse', 'Fuse_1812_4532Metric', 'PTC 0.5A/60V', 10.0, 4.2, 90, {'1': 'VBAT', '2': 'VBAT_F'},
     'mSMD050-60V (o.ae. 1812 PTC, Ihold 0.5 A, >=33 V)', '', 'Ruecksetzbare Sicherung')
part('D5', 'Diode_SMD', 'D_SMB', 'SMBJ33A', 2.3, 5.0, 90, {'1': 'VBAT_F', '2': 'GND'},
     'SMBJ33A', '', 'TVS 600 W unidirektional, 33 V Standoff')
part('D1', 'Diode_SMD', 'D_SOD-123', 'B5819W', 3.0, 10.6, 0, {'1': 'VIN', '2': 'VBAT_F'},
     'B5819W', 'C8598', 'Schottky 40 V/1 A, Verpolschutz')
# ------------------------------------------------------------------ base: CAN (F, bar left)
part('U2', 'Package_SO', 'SOIC-8_3.9x4.9mm_P1.27mm', 'TJA1042T/3', 11.0, 14.65, 90,
     {'1': 'CAN_TX', '2': 'GND', '3': '+5V', '4': 'CAN_RX', '5': '+3V3', '6': 'CANL', '7': 'CANH', '8': 'PERI_EN'},
     'TJA1042T/3/1J', 'C132227', 'HS-CAN-Transceiver, VIO 3.3 V; STB haengt an PERI_EN')
part('C7', C, C0603, '100nF/50V', 14.8, 16.5, 90, {'1': '+5V', '2': 'GND'}, 'CC0603KRX7R9BB104', 'C14663', '')
part('C8', C, C0603, '100nF/50V', 14.8, 12.0, 90, {'1': 'GND', '2': '+3V3'}, 'CC0603KRX7R9BB104', 'C14663', '')
part('D4', TO, SOT23, 'NUP2105L', 11.0, 9.2, 90, {'1': 'CANH', '2': 'CANL', '3': 'GND'},
     'NUP2105LT1G', '', 'CAN-ESD-Schutz')
part('R4', R, R0603, '470k 1%', 5.6, 12.6, 0, {'1': 'VBAT_F', '2': 'VBAT_SENSE'}, '0603WAF4703T5E', 'C23178', '')
part('R5', R, R0603, '56k 1%', 5.6, 14.2, 0, {'1': 'GND', '2': 'VBAT_SENSE'}, '0603WAF5602T5E', 'C23206', '')
part('C9', C, C0603, '100nF/50V', 5.6, 15.8, 0, {'1': 'GND', '2': 'VBAT_SENSE'}, 'CC0603KRX7R9BB104', 'C14663', '')
# ------------------------------------------------------------------ base: microSD + switched 3V3 rail VPERI (F, bar right)
part('J2', 'Connector_Card', 'microSD_HC_Hirose_DM3AT-SF-PEJM5', 'microSD', W - 8.725, 8.2, 90,
     {'1': 'SD_DAT2', '2': 'SD_CS', '3': 'SD_MOSI', '4': 'VPERI', '5': 'SD_CLK', '6': 'GND', '7': 'SD_MISO',
      '8': 'SD_DAT1', '11': 'GND'}, 'DM3AT-SF-PEJM5', 'C114218', 'microSD Push-Push')
part('C11', C, C0805, '10uF/25V', 19.8, 9.5, 90, {'1': 'GND', '2': 'VPERI'}, 'CL21A106KAYNNNE', 'C15850', '')
part('C12', C, C0603, '100nF/50V', 21.6, 9.5, 90, {'1': 'GND', '2': 'VPERI'}, 'CC0603KRX7R9BB104', 'C14663', '')
part('R11', R, R0603, '47k', 20.9, 12.6, 0, {'1': 'VPERI', '2': 'SD_DAT1'}, '0603WAF4702T5E', 'C25819', 'Pull-up DAT1')
part('R12', R, R0603, '47k', 20.9, 5.4, 0, {'1': 'VPERI', '2': 'SD_DAT2'}, '0603WAF4702T5E', 'C25819', 'Pull-up DAT2')
part('Q1', TO, SOT23, 'AO3401A', 19.6, 16.6, 0, {'1': 'PERI_GATE', '2': '+3V3', '3': 'VPERI'},
     'AO3401A', 'C15127', 'P-MOSFET, schaltet VPERI (SD, GNSS)')
part('R6', R, R0402, '1M', 17.0, 16.6, 90, {'1': '+3V3', '2': 'PERI_GATE'}, '0402WGF1004TCE', '', '')
part('C10', C, C0402, '100nF/16V', 16.0, 16.6, 90, {'1': '+3V3', '2': 'PERI_GATE'}, 'CL05B104KO5NNNC', 'C1525', 'Soft-Start')
part('R7', R, R0402, '47k', 18.66, 14.0, 90, {'1': 'PERI_GATE', '2': 'PERI_EN'}, '0402WGF4702TCE', '', '')
# ------------------------------------------------------------------ base: buck 12 V -> 5.15 V (B, bar lower row)
B1Y = 14.6
part('C2', C, C1206, '4.7uF/50V', 14.3, B1Y, 90, {'1': 'GND', '2': 'VIN'}, 'CL31A475KBHNNNE', 'C29823', 'X5R/X7R 50 V', 'B')
part('C1', C, C1206, '4.7uF/50V', 16.9, B1Y, 90, {'1': 'GND', '2': 'VIN'}, 'CL31A475KBHNNNE', 'C29823', 'X5R/X7R 50 V', 'B')
part('U1', TO, TSOT6, 'LMR16006XDDCR', 20.5, 14.0, 90,
     {'1': 'CB', '2': 'GND', '3': 'FB', '4': 'SHDN', '5': 'VIN', '6': 'SW'},
     'LMR16006XDDCR', 'C87080', 'Buck 4-60 V, 0.6 A, 700 kHz, Iq 28 uA', 'B')
part('C4', C, C0603, '100nF/50V', 22.9, 14.0, 90, {'1': 'CB', '2': 'SW'}, 'CC0603KRX7R9BB104', 'C14663', 'Bootstrap', 'B')
part('R3', R, R0603, '47k 1%', 19.7, 17.4, 0, {'1': 'GND', '2': 'FB'}, '0603WAF4702T5E', 'C25819', 'FB unten', 'B')
part('R2', R, R0603, '270k 1%', 21.9, 18.75, 0, {'1': 'FB', '2': '+5V'}, '0603WAF2703T5E', '', 'FB oben', 'B')
part('D2', 'Diode_SMD', SMA, 'SS16', 25.0, 14.0, 90, {'1': 'SW', '2': 'GND'},
     'SS16 (60 V/1 A Schottky, SMA)', '', 'Freilaufdiode', 'B')
part('L1', 'Inductor_SMD', 'L_Sunlord_SWPA5040S', '22uH', 30.0, 14.3, 0, {'1': 'SW', '2': '+5V'},
     'SWPA5040S220MT', '', '22 uH, Isat >= 1.2 A, 5x5x4 mm geschirmt', 'B')
part('C5', C, C0805, '10uF/25V', 34.2, 14.3, 90, {'1': '+5V', '2': 'GND'}, 'CL21A106KAYNNNE', 'C15850', '', 'B')
part('C6', C, C0805, '10uF/25V', 36.4, 14.3, 90, {'1': '+5V', '2': 'GND'}, 'CL21A106KAYNNNE', 'C15850', '', 'B')
part('D3', 'Diode_SMD', 'D_SOD-123', 'B5819W', 37.4, 43.1, 0, {'1': 'VBUS', '2': '+5V'},
     'B5819W', 'C8598', 'Entkopplung Buck <-> USB-VBUS', 'B')

# ------------------------------------------------------------------ option GPS (B, bar left)
GX, GY = 6.0, 12.7
part('U5', 'RF_GPS', 'Quectel_L76', 'L76K', GX, GY, 90,
     {'1': 'GND', '2': 'GNSS_TX', '6': '+3V3', '8': 'VPERI', '10': 'GND', '11': 'GNSS_RF', '12': 'GND', '14': 'GNSS_VRF'},
     'L76KB-A58', 'C2916234', 'GNSS GPS/BeiDou/GLONASS, UART 9600 Bd', 'B', 'gps')
part('J4', 'Connector_Coaxial', 'U.FL_Hirose_U.FL-R-SMT-1_Vertical', 'U.FL GNSS', 4.4, 3.0, 0,
     {'1': 'GNSS_ANT', '2': 'GND'}, 'U.FL-R-SMT-1(80)', '', 'Antennenbuchse GNSS (aktive Antenne)', 'B', 'gps')
part('C17', C, C0402, '100pF', 2.7, 5.85, 90, {'1': 'GNSS_RF', '2': 'GNSS_ANT'}, 'CL05C101JB5NNNC', '', 'DC-Block', 'B', 'gps')
part('L3', 'Inductor_SMD', 'L_0402_1005Metric', '47nH', 1.3, 3.9, 90, {'1': 'GNSS_ANT', '2': 'GNSS_BIAS'}, 'LQG15HS47NJ02D', '', 'bias tee (active antenna only)', 'B', 'gps')
part('R16', R, R0402, '10R', 1.3, 1.7, 90, {'1': 'GNSS_BIAS', '2': 'GNSS_VRF'}, '0402WGF100JTCE', '', 'bias tee (active antenna only)', 'B', 'gps')
part('C18', C, C0402, '100nF/16V', 11.6, 16.0, 90, {'1': 'VPERI', '2': 'GND'}, 'CL05B104KO5NNNC', 'C1525', '', 'B', 'gps')
part('C19', C, C0603, '4.7uF/10V', 11.7, 12.6, 90, {'1': 'VPERI', '2': 'GND'}, 'CL10A475KP8NNNC', '', '', 'B', 'gps')

# ------------------------------------------------------------------ option LTE: buck 12 V -> 3.7 V (B, bar upper right)
part('C13', C, C1206, '4.7uF/50V', 25.2, 4.6, 90, {'1': 'GND', '2': 'VIN'}, 'CL31A475KBHNNNE', 'C29823', 'X5R/X7R 50 V', 'B', 'lte')
part('U3', TO, TSOT6, 'LMR16006XDDCR', 28.6, 4.4, 90,
     {'1': 'CB2', '2': 'GND', '3': 'FB2', '4': 'MDM_EN', '5': 'VIN', '6': 'SW2'},
     'LMR16006XDDCR', 'C87080', 'Buck fuer Modem, per MDM_EN geschaltet', 'B', 'lte')
part('C14', C, C0603, '100nF/50V', 30.6, 4.4, 90, {'1': 'CB2', '2': 'SW2'}, 'CC0603KRX7R9BB104', 'C14663', 'Bootstrap', 'B', 'lte')
part('R14', R, R0402, '47k 1%', 27.6, 7.3, 0, {'1': 'GND', '2': 'FB2'}, '0402WGF4702TCE', '', 'FB unten', 'B', 'lte')
part('R13', R, R0402, '180k 1%', 27.6, 8.6, 0, {'1': 'VMOD', '2': 'FB2'}, '0402WGF1803TCE', '', 'FB oben -> 3,7 V', 'B', 'lte')
part('R15', R, R0402, '100k', 25.0, 8.6, 0, {'1': 'GND', '2': 'MDM_EN'}, '0402WGF1003TCE', '', 'Modem-Buck aus, solange ESP schlaeft', 'B', 'lte')
part('D6', 'Diode_SMD', SMA, 'SS16', 32.7, 4.6, 90, {'1': 'SW2', '2': 'GND'}, 'SS16 (60 V/1 A Schottky, SMA)', '', 'Freilaufdiode', 'B', 'lte')
part('L2', 'Inductor_SMD', 'L_Sunlord_SWPA5040S', '22uH', 36.9, 3.5, 0, {'1': 'SW2', '2': 'VMOD'},
     'SWPA5040S220MT', '', '22 uH, Isat >= 1.2 A', 'B', 'lte')
part('C15', C, C0805, '10uF/25V', 36.9, 7.9, 0, {'1': 'VMOD', '2': 'GND'}, 'CL21A106KAYNNNE', 'C15850', '', 'B', 'lte')
# ------------------------------------------------------------------ option LTE: modem, SIM, antenna (F, under the Zero)
SARA = {n: 'GND' for n in [1, 3, 5, 14, 20, 21, 22, 30, 32, 43, 50, 54, 55, 57, 58, 59, 60, 61, 63, 64] + list(range(65, 97))}
SARA.update({4: 'V_INT', 9: 'GND', 10: 'GND', 12: 'MDM_TXD', 13: 'MDM_RXD', 15: 'MDM_PWRON',
             38: 'SIM_CLK', 39: 'SIM_IO', 40: 'SIM_RST', 41: 'VSIM', 51: 'VMOD', 52: 'VMOD', 53: 'VMOD', 56: 'LTE_ANT'})
part('U4', 'RF_GSM', 'ublox_SARA_LGA-96', 'SARA-R510S', MX, MY, 180, {str(k): v for k, v in SARA.items()},
     'SARA-R510S-01B', 'C5276608', 'LTE-M/NB-IoT-Modem, UART 1,8 V; RTS/DTR an GND', 'F', 'lte')
part('U6', 'Package_DFN_QFN', 'DFN-8-1EP_6x5mm_P1.27mm_EP2x2mm', 'eSIM MFF2', 19.4, 25.3, 90,
     {'1': 'GND', '3': 'SIM_IO', '6': 'SIM_CLK', '7': 'SIM_RST', '8': 'VSIM'},
     'MFF2-SIM-Chip (z. B. 1NCE, emnify, Soracom)', '', 'beigestellt; Pin 1 GND, 3 I/O, 6 CLK, 7 RST, 8 VCC', 'F', 'lte')
part('C21', C, C0402, '100nF/16V', 19.4, 30.1, 0, {'1': 'VSIM', '2': 'GND'}, 'CL05B104KO5NNNC', 'C1525', '', 'F', 'lte')
part('C16', C, C1206, '100uF/6.3V', 18.3, 35.4, 90, {'1': 'GND', '2': 'VMOD'}, 'CL31A107MQHNNNE', '', 'Puffer fuer Sendespitzen', 'F', 'lte')
part('C20', C, C1206, '100uF/6.3V', 20.9, 35.4, 90, {'1': 'GND', '2': 'VMOD'}, 'CL31A107MQHNNNE', '', 'Puffer fuer Sendespitzen', 'F', 'lte')
part('C22', C, C0402, '100nF/16V', 21.2, 39.0, 0, {'1': 'GND', '2': 'VMOD'}, 'CL05B104KO5NNNC', 'C1525', '', 'F', 'lte')
part('J3', 'Connector_Coaxial', 'U.FL_Hirose_U.FL-R-SMT-1_Vertical', 'U.FL LTE', 19.5, 42.3, 90,
     {'1': 'LTE_ANT', '2': 'GND'}, 'U.FL-R-SMT-1(80)', '', 'Antennenbuchse LTE', 'F', 'lte')
# ------------------------------------------------------------------ option LTE: 1.8 V <-> 3.3 V (B, strip beyond the Zero)
part('Q2', TO, SOT23, 'BSS138', 23.7, 42.9, 90, {'1': 'V_INT', '2': 'MDM_TXD', '3': 'ESP_TX'}, 'BSS138', '', 'Pegelwandler ESP TX -> Modem', 'B', 'lte')
part('Q3', TO, SOT23, 'BSS138', 27.7, 42.9, 90, {'1': 'V_INT', '2': 'MDM_RXD', '3': 'ESP_RX'}, 'BSS138', '', 'Pegelwandler Modem -> ESP RX', 'B', 'lte')
part('Q4', TO, SOT23, 'BSS138', 32.3, 42.9, 90, {'1': 'MDM_PWRKEY', '2': 'GND', '3': 'MDM_PWRON'}, 'BSS138', '', 'PWR_ON-Taster (Open Drain)', 'B', 'lte')
part('R17', R, R0402, '10k', 21.3, 41.6, 90, {'1': 'V_INT', '2': 'MDM_TXD'}, '0402WGF1002TCE', 'C25744', '', 'B', 'lte')
part('R18', R, R0402, '10k', 30.0, 41.6, 90, {'1': '+3V3', '2': 'ESP_RX'}, '0402WGF1002TCE', 'C25744', '', 'B', 'lte')
part('R19', R, R0402, '100k', 34.6, 41.6, 90, {'1': 'MDM_PWRKEY', '2': 'GND'}, '0402WGF1003TCE', '', '', 'B', 'lte')

ZERO = {1: ('5V', 'VBUS'), 2: ('GND', 'GND'), 3: ('3V3', '+3V3'), 4: ('GP0', 'MDM_PWRKEY'), 5: ('GP1', 'VBAT_SENSE'),
        6: ('GP2', 'MDM_EN'), 7: ('GP3', 'PERI_EN'), 8: ('GP4', 'CAN_RX'), 9: ('GP5', 'CAN_TX'),
        10: ('GP6', 'GNSS_TX'), 11: ('GP7', 'SD_MOSI'), 12: ('GP8', 'SD_CLK'), 13: ('GP9', 'SD_MISO'),
        14: ('GP10', 'SD_CS'), 15: ('USB_P', None), 16: ('USB_N', None), 17: ('RX', 'ESP_RX'), 18: ('TX', 'ESP_TX')}
OBD = {16: ('VBAT', 'F'), 14: ('CANL', 'F'), 4: ('GND', 'B'), 5: ('GND', 'B'), 6: ('CANH', 'B')}
def obd_x(pin):
    col = pin if pin <= 8 else pin - 8
    return CX - (col - 4.5) * 4.0

POWER = ['VBAT', 'VBAT_F', 'VIN', 'SW', 'SW2', '+5V', 'VBUS', '+3V3', 'VPERI', 'VMOD', 'GND']
RF = ['LTE_ANT', 'GNSS_ANT', 'GNSS_RF']
VARIANTS = {'base': ('base',), 'gps': ('base', 'gps'), 'lte': ('base', 'lte'), 'full': ('base', 'gps', 'lte')}
def variant_refs(v): return [r for r, p in P.items() if p['var'] in VARIANTS[v]]

def mm(x, y): return VECTOR2I(FromMM(x), FromMM(y))
OUTLINE = [(0, 0), (W, 0), (W, H), (NOTCH_X, H), (NOTCH_X, BAR), (0, BAR)]

def build():
    b = pcbnew.BOARD(); b.SetCopperLayerCount(4)
    nets = {}
    def net(name):
        if name not in nets:
            n = pcbnew.NETINFO_ITEM(b, name); b.Add(n); nets[name] = n
        return nets[name]
    for i in range(len(OUTLINE)):
        s = pcbnew.PCB_SHAPE(b); s.SetShape(pcbnew.SHAPE_T_SEGMENT)
        s.SetStart(mm(*OUTLINE[i])); s.SetEnd(mm(*OUTLINE[(i + 1) % len(OUTLINE)]))
        s.SetLayer(pcbnew.Edge_Cuts); s.SetWidth(FromMM(0.1)); b.Add(s)

    for ref, p in P.items():
        fp = pcbnew.FootprintLoad(LIB + p['lib'] + '.pretty', p['fp'])
        fp.SetReference(ref); fp.SetValue(p['val']); fp.SetPosition(mm(p['x'], p['y']))
        fp.Reference().SetVisible(False); fp.Value().SetVisible(False)
        b.Add(fp)
        if p['lib'] == 'Connector_Coaxial':                  # void under the centre pin: own layer + adjacent plane only
            for z in fp.Zones():
                ls = pcbnew.LSET()
                for l in ((pcbnew.F_Cu, pcbnew.In1_Cu) if p['side'] == 'F' else (pcbnew.F_Cu, pcbnew.In1_Cu)): ls.AddLayer(l)
                z.SetLayerSet(ls)
        if p['side'] == 'B': fp.Flip(mm(p['x'], p['y']), True)
        fp.SetOrientationDegrees(p['rot'])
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

    # --- M1: ESP32-C5-Zero, soldered flat on B by its castellated edge (SMD pads only: F below stays free for the modem)
    m = pcbnew.FOOTPRINT(b); m.SetReference('M1'); m.SetValue('ESP32-C5-Zero')
    m.SetPosition(mm(0, 0)); m.SetAttributes(pcbnew.FP_SMD | pcbnew.FP_EXCLUDE_FROM_POS_FILES)
    m.Reference().SetVisible(False); m.Value().SetVisible(False); b.Add(m)
    for pin, (label, n) in ZERO.items():
        rowB = pin <= 9
        x = Z_X[pin - 1] if rowB else Z_X[18 - pin]
        y = Z_ROW_B if rowB else Z_ROW_A
        pad = pcbnew.PAD(m); pad.SetNumber(str(pin)); pad.SetAttribute(pcbnew.PAD_ATTRIB_SMD)
        pad.SetShape(pcbnew.PAD_SHAPE_RECT if pin == 1 else pcbnew.PAD_SHAPE_ROUNDRECT); pad.SetRoundRectRadiusRatio(0.25)
        pad.SetSize(VECTOR2I(FromMM(1.6), FromMM(3.2)))
        ls = pcbnew.LSET(); ls.AddLayer(pcbnew.B_Cu); ls.AddLayer(pcbnew.B_Mask); pad.SetLayerSet(ls); pad.SetPinFunction(label)
        yc = y + (0.6 if rowB else -0.6)                       # copper reaches 0.8 mm past the module edge
        m.Add(pad); pad.SetPosition(mm(x, yc)); pad.SetPos0(mm(x, yc))
        if n: pad.SetNet(net(n))
        text(m, {'USB_P': 'D+', 'USB_N': 'D-'}.get(label, label), x, y + (-2.75 if rowB else 2.75), pcbnew.B_SilkS, 0.8, 90)
    x0, x1, y0, y1 = W - 28, W, Z_Y0, Z_Y0 + 18
    for a in [(NOTCH_X + 0.4, y0 - 1.25, NOTCH_X + 0.4, y0 + 0.6), (x1 - 0.4, y0 + 0.2, x1 - 0.4, y0 + 4.2), (x1 - 0.4, y1 - 4.2, x1 - 0.4, y1 - 0.2)]:
        line(m, *a, pcbnew.B_SilkS)
    for a in [(x0, y0, x1, y0), (x1, y0, x1, y1), (x1, y1, x0, y1), (x0, y1, x0, y0)]:
        line(m, *a, pcbnew.B_Fab, 0.1); line(m, *a, pcbnew.B_CrtYd, 0.05)
    text(m, '< USB', W - 5.5, Z_Y0 + 8.4, pcbnew.B_SilkS, 1.0)
    text(m, 'ESP32-C5-Zero', W - 14, Z_Y0 + 10.6, pcbnew.B_SilkS, 1.0)
    text(m, 'ANT >', NOTCH_X + 3.4, Z_Y0 + 8.4, pcbnew.B_SilkS, 0.8)

    # --- J1: OBD-II solder-tail pads
    j = pcbnew.FOOTPRINT(b); j.SetReference('J1'); j.SetValue('OBD2 J1962M')
    j.SetPosition(mm(0, 0)); j.SetAttributes(pcbnew.FP_EXCLUDE_FROM_POS_FILES)
    j.Reference().SetVisible(False); j.Value().SetVisible(False); b.Add(j)
    for pin, (n, side) in OBD.items():
        pad = pcbnew.PAD(j); pad.SetNumber(str(pin)); pad.SetAttribute(pcbnew.PAD_ATTRIB_SMD)
        pad.SetShape(pcbnew.PAD_SHAPE_RECT); pad.SetSize(VECTOR2I(FromMM(2.6), FromMM(7.0)))
        ls = pcbnew.LSET()
        for l in ((pcbnew.F_Cu, pcbnew.F_Mask) if side == 'F' else (pcbnew.B_Cu, pcbnew.B_Mask)): ls.AddLayer(l)
        pad.SetLayerSet(ls); j.Add(pad); pad.SetZoneConnection(pcbnew.ZONE_CONNECTION_THERMAL)
        pad.SetPosition(mm(obd_x(pin), 5.0)); pad.SetPos0(mm(obd_x(pin), 5.0)); pad.SetNet(net(n))
    for s, x, y, lay in [('4', obd_x(4), 9.2, pcbnew.B_SilkS), ('5', obd_x(5), 9.2, pcbnew.B_SilkS), ('6', obd_x(6), 9.2, pcbnew.B_SilkS),
                         ('16', obd_x(16), 9.3, pcbnew.F_SilkS), ('14', obd_x(14), 0.75, pcbnew.F_SilkS)]:
        text(j, s, x, y, lay, 0.8)

    for s, x, y, lay, size in [('OBD2-Logger C5 v2.0', 26.0, 33.6, pcbnew.B_SilkS, 0.8), ('GNSS', 6.0, 12.7, pcbnew.B_SilkS, 0.8),
                               ('LTE', 19.5, 44.95, pcbnew.F_SilkS, 0.8), ('eSIM', 19.6, 21.6, pcbnew.F_SilkS, 0.8)]:
        t = pcbnew.PCB_TEXT(b); t.SetText(s); t.SetPosition(mm(x, y)); t.SetLayer(lay)
        t.SetTextSize(VECTOR2I(FromMM(size), FromMM(size))); t.SetTextThickness(FromMM(size * 0.15))
        if lay == pcbnew.B_SilkS: t.SetMirrored(True)
        b.Add(t)

    ds = b.GetDesignSettings()
    ds.m_MinClearance = FromMM(0.15); ds.m_TrackMinWidth = FromMM(0.15)
    ds.m_ViasMinSize = FromMM(0.5); ds.m_MinThroughDrill = FromMM(0.3)
    ds.m_CopperEdgeClearance = FromMM(0.3)
    return b

def write_project(path):
    base = dict(bus_width=12, diff_pair_gap=0.25, diff_pair_via_gap=0.25, diff_pair_width=0.2, line_style=0,
                microvia_diameter=0.3, microvia_drill=0.1, pcb_color='rgba(0, 0, 0, 0.000)',
                schematic_color='rgba(0, 0, 0, 0.000)', wire_width=6)
    classes = [dict(base, name='Default', clearance=0.15, track_width=0.2, via_diameter=0.6, via_drill=0.3),
               dict(base, name='Power', clearance=0.15, track_width=0.4, via_diameter=0.6, via_drill=0.3),
               dict(base, name='RF50', clearance=0.15, track_width=0.35, via_diameter=0.6, via_drill=0.3)]
    pro = {'board': {'design_settings': {'rules': {'min_clearance': 0.15, 'min_track_width': 0.15,
                                                   'min_via_diameter': 0.5, 'min_through_hole_diameter': 0.3,
                                                   'min_copper_edge_clearance': 0.3, 'min_hole_clearance': 0.25,
                                                   'min_hole_to_hole': 0.25, 'min_via_annular_width': 0.1,
                                                   'min_silk_clearance': 0.0, 'solder_mask_to_copper_clearance': 0.0}}},
           'meta': {'filename': path.split('/')[-1], 'version': 1},
           'net_settings': {'classes': classes, 'meta': {'version': 3},
                            'netclass_patterns': [{'netclass': 'Power', 'pattern': n} for n in POWER] +
                                                 [{'netclass': 'RF50', 'pattern': n} for n in RF]}}
    json.dump(pro, open(path, 'w'), indent=2)

if __name__ == '__main__':
    write_project(OUT + '.kicad_pro')
    pcbnew.SaveBoard(OUT + '.kicad_pcb', build())
    b = pcbnew.LoadBoard(OUT + '.kicad_pcb'); b.BuildConnectivity()
    print('saved', OUT + '.kicad_pcb', 'footprints:', len(b.GetFootprints()), 'nets:', b.GetNetCount())
