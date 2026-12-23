"""Schematic of OBD2-Logger C5 v1.0 as two reportlab Drawings, drawn by hand from fab/obd2logger_netlist.txt.
Coordinates in mm, y grows downwards. Used by make_guide.py."""
from reportlab.graphics.shapes import Drawing, Line, Rect, Circle, String, Polygon
from reportlab.lib import colors
from reportlab.lib.units import mm

W, H = 174, 236
INK = colors.black
NET = colors.HexColor("#1f5fa8")


class Sheet:
    def __init__(self):
        self.d = Drawing(W * mm, H * mm)
        self.d.hAlign = "CENTER"
        self.oy = 0  # shifts everything drawn from now on down

    def P(self, x, y):
        return x * mm, (H - y - self.oy) * mm

    def wire(self, *pts, color=INK, width=0.9):
        for (x1, y1), (x2, y2) in zip(pts, pts[1:]):
            self.d.add(Line(*self.P(x1, y1), *self.P(x2, y2), strokeColor=color, strokeWidth=width))

    def text(self, x, y, s, size=7, anchor="start", bold=False, color=INK):
        self.d.add(String(*self.P(x, y), s, fontName="Helvetica-Bold" if bold else "Helvetica",
                          fontSize=size, textAnchor=anchor, fillColor=color))

    def dot(self, x, y):
        self.d.add(Circle(*self.P(x, y), 0.6 * mm, fillColor=INK, strokeColor=None))

    def rect(self, x, y, w, h, fill=None, width=0.8):
        X, Y = self.P(x, y + h)
        self.d.add(Rect(X, Y, w * mm, h * mm, fillColor=fill, strokeColor=INK, strokeWidth=width))

    def gnd(self, x, y):
        self.wire((x, y), (x, y + 2))
        for i, half in enumerate((2.2, 1.4, 0.6)):
            self.wire((x - half, y + 2 + 0.8 * i), (x + half, y + 2 + 0.8 * i))

    def net(self, x, y, name, anchor="start"):
        self.text(x + (1 if anchor == "start" else -1), y + 0.9, name, 7, anchor, True, NET)

    def title(self, y, s):
        self.text(0, y, s, 10, bold=True)
        self.wire((0, y + 1.5), (W, y + 1.5), color=colors.HexColor("#999999"), width=0.4)

    # two-terminal parts between (x1,y1) and (x2,y2), horizontal or vertical
    def _axis(self, x1, y1, x2, y2):
        v = x1 == x2
        cx, cy = (x1 + x2) / 2, (y1 + y2) / 2
        return v, cx, cy, (1 if (y2 > y1 if v else x2 > x1) else -1)

    def _label(self, v, cx, cy, ref, val):
        if v:
            self.text(cx + 2.2, cy - 0.3, ref, 6.5, bold=True); self.text(cx + 2.2, cy + 2.4, val, 6.5)
        else:
            self.text(cx, cy - 2.5, f"{ref} {val}", 6.5, "middle")

    def _body(self, x1, y1, x2, y2, half):
        v, cx, cy, s = self._axis(x1, y1, x2, y2)
        if v:
            self.wire((x1, y1), (cx, cy - half * s)); self.wire((cx, cy + half * s), (x2, y2))
        else:
            self.wire((x1, y1), (cx - half * s, cy)); self.wire((cx + half * s, cy), (x2, y2))
        return v, cx, cy, s

    def res(self, x1, y1, x2, y2, ref, val, fuse=False):
        v, cx, cy, _ = self._body(x1, y1, x2, y2, 3)
        if v:
            self.rect(cx - 1.1, cy - 3, 2.2, 6)
        else:
            self.rect(cx - 3, cy - 1.1, 6, 2.2)
        if fuse:
            self.wire((cx, cy - 3), (cx, cy + 3)) if v else self.wire((cx - 3, cy), (cx + 3, cy))
        self._label(v, cx, cy, ref, val)

    def ind(self, x1, y1, x2, y2, ref, val):
        v, cx, cy, _ = self._body(x1, y1, x2, y2, 3.5)
        self.rect(cx - 3.5, cy - 1, 7, 2, fill=INK) if not v else self.rect(cx - 1, cy - 3.5, 2, 7, fill=INK)
        self._label(v, cx, cy, ref, val)

    def cap(self, x1, y1, x2, y2, ref, val):
        v, cx, cy, _ = self._body(x1, y1, x2, y2, 0.5)
        for o in (-0.5, 0.5):
            if v:
                self.wire((cx - 1.8, cy + o), (cx + 1.8, cy + o), width=1.1)
            else:
                self.wire((cx + o, cy - 1.8), (cx + o, cy + 1.8), width=1.1)
        self._label(v, cx, cy, ref, val)

    def diode(self, xa, ya, xk, yk, ref, val, tvs=False):
        """anode at (xa,ya), cathode at (xk,yk)"""
        v, cx, cy, s = self._body(xa, ya, xk, yk, 1.4)
        if v:
            tri = [(cx - 1.5, cy - 1.4 * s), (cx + 1.5, cy - 1.4 * s), (cx, cy + 1.4 * s)]
            bar = ((cx - 1.6, cy + 1.4 * s), (cx + 1.6, cy + 1.4 * s))
        else:
            tri = [(cx - 1.4 * s, cy - 1.5), (cx - 1.4 * s, cy + 1.5), (cx + 1.4 * s, cy)]
            bar = ((cx + 1.4 * s, cy - 1.6), (cx + 1.4 * s, cy + 1.6))
        self.d.add(Polygon([c for p in tri for c in self.P(*p)], fillColor=INK, strokeColor=INK, strokeWidth=0.5))
        self.wire(*bar, width=1.0)
        if tvs:  # small hooks on the bar
            (bx1, by1), (bx2, by2) = bar
            if v:
                self.wire((bx1, by1), (bx1, by1 - 0.8 * s)); self.wire((bx2, by2), (bx2, by2 + 0.8 * s))
            else:
                self.wire((bx1, by1), (bx1 - 0.8 * s, by1)); self.wire((bx2, by2), (bx2 + 0.8 * s, by2))
        self._label(v, cx, cy, ref, val)

    def ic(self, x, y, w, h, ref, val, left=(), right=(), bottom=()):
        """pins: (name, number, y-offset or x-offset). Returns {name: (x, y) of pin end}."""
        self.rect(x, y, w, h, fill=colors.HexColor("#f4f4f4"))
        self.text(x + w / 2, y - 1.2, ref, 7.5, "middle", True)
        self.text(x + w / 2, y + h + 3.2, val, 6.5, "middle")
        ends = {}
        for name, num, o in left:
            self.wire((x - 3, y + o), (x, y + o)); self.text(x + 1, y + o + 0.9, name, 6.5)
            self.text(x - 1.5, y + o - 0.6, str(num), 5, "middle"); ends[name] = (x - 3, y + o)
        for name, num, o in right:
            self.wire((x + w, y + o), (x + w + 3, y + o)); self.text(x + w - 1, y + o + 0.9, name, 6.5, "end")
            self.text(x + w + 1.5, y + o - 0.6, str(num), 5, "middle"); ends[name] = (x + w + 3, y + o)
        for name, num, o in bottom:
            self.wire((x + o, y + h), (x + o, y + h + 3)); self.text(x + o, y + h - 1.2, name, 6.5, "middle")
            ends[name] = (x + o, y + h + 3)
        return ends


def sheet1():
    s = Sheet()
    # ---------- power ----------
    s.title(5, "Versorgung: OBD-12 V -> Schutz -> Buck 5,16 V")
    y = 22
    s.net(14, y, "OBD 16 (VBAT)", "end")
    s.res(14, y, 28, y, "F1", "PTC 0,5 A", fuse=True)
    s.wire((28, y), (64, y)); s.dot(34, y); s.dot(48, y)
    s.diode(34, 44, 34, y, "D5", "SMBJ33A", tvs=True); s.gnd(34, 44)
    s.res(48, y, 48, 36, "R4", "470k"); s.dot(48, 36)
    s.res(48, 36, 48, 50, "R5", "56k"); s.gnd(48, 50)
    s.wire((48, 36), (58, 36)); s.cap(58, 36, 58, 50, "C9", "100n"); s.gnd(58, 50)
    s.dot(58, 36); s.wire((58, 36), (64, 36)); s.net(64, 36, "VBAT_SENSE")
    s.text(65, 40, "-> GP1 (ADC)", 6)
    s.diode(64, y, 76, y, "D1", "B5819W")
    s.text(70, y + 5, "Verpolschutz", 5.5, "middle")
    s.wire((76, y), (99, y)); s.dot(82, y); s.dot(91, y)
    s.text(77, y - 1.2, "VIN", 6, bold=True, color=NET)
    s.cap(82, y, 82, 36, "C1", "4,7µ"); s.gnd(82, 36)
    s.cap(91, y, 91, 36, "C2", "4,7µ"); s.gnd(91, 36)
    s.text(86.5, 46, "C1/C2: 50 V", 5.5, "middle")
    u1 = s.ic(102, 16, 24, 28, "U1", "LMR16006X",
              left=(("VIN", 5, 6), ("SHDN offen", 4, 14), ("GND", 2, 22)),
              right=(("CB", 1, 4), ("SW", 6, 12), ("FB", 3, 22)))
    gx, gy = u1["GND"]; s.gnd(gx, gy)
    cbx, cby = u1["CB"]; swx, swy = u1["SW"]
    s.wire((cbx, cby), (133, cby)); s.cap(133, cby, 133, swy, "C4", "100n")
    s.wire((swx, swy), (141, swy)); s.dot(133, swy); s.dot(141, swy)
    s.diode(141, 46, 141, swy, "D2", "SS16"); s.gnd(141, 46)
    s.ind(141, swy, 156, swy, "L1", "22µH")
    s.wire((156, swy), (172, swy)); s.dot(160, swy); s.dot(167, swy)
    s.cap(160, swy, 160, 42, "C5", "10µ"); s.gnd(160, 42)
    s.cap(167, swy, 167, 42, "C6", "10µ"); s.gnd(167, 42)
    s.wire((172, swy), (172, swy - 6)); s.net(172, swy - 7, "+5V", "end")
    s.wire((172, swy), (172, 60), (152, 60)); s.res(152, 60, 134, 60, "R2", "270k 1%")
    fx, fy = u1["FB"]; s.wire((fx, fy), (131, fy), (131, 60), (134, 60)); s.dot(131, 60)
    s.res(131, 60, 131, 74, "R3", "47k 1%"); s.gnd(131, 74)
    s.text(60, 70, "Ausgang = 0,765 V x (1 + R2/R3) = 5,16 V;  VBAT = U(GP1) x 9,39", 6)
    s.text(60, 75, "SHDN offen = Regler an (interner Pull-up, laut TI-Datenblatt zulässig)", 5.5)

    can(s)
    return s.d


def can(s, esd="NUP2105L"):
    s.title(90, "CAN-Transceiver")
    u2 = s.ic(62, 100, 34, 40, "U2", "TJA1042T/3",
              left=(("TXD", 1, 4), ("RXD", 4, 12), ("STB", 8, 20), ("VIO", 5, 28), ("GND", 2, 36)),
              right=(("VCC", 3, 4), ("CANH", 7, 18), ("CANL", 6, 26)))
    for name, sig in (("TXD", "CAN_TX <- GP5"), ("RXD", "CAN_RX -> GP4"), ("STB", "CAN_STB <- GP0")):
        x, y = u2[name]; s.wire((x, y), (40, y)); s.net(40, y, sig, "end")
    x, y = u2["VIO"]; s.wire((x, y), (40, y)); s.net(40, y, "+3V3", "end"); s.dot(46, y)
    s.cap(46, y, 46, y + 14, "C8", "100n"); s.gnd(46, y + 14)
    x, y = u2["GND"]; s.wire((x, y), (55, y)); s.gnd(55, y)
    x, y = u2["VCC"]; s.wire((x, y), (124, y)); s.net(124, y, "+5V"); s.dot(110, y)
    s.cap(110, y, 110, y + 9, "C7", "100n"); s.gnd(110, y + 9)
    xh, yh = u2["CANH"]; xl, yl = u2["CANL"]
    s.wire((xh, yh), (140, yh)); s.net(140, yh, "OBD 6 (CAN-H)")
    s.wire((xl, yl), (140, yl)); s.net(140, yl, "OBD 14 (CAN-L)")
    s.dot(118, yh); s.dot(126, yl)
    s.wire((118, yh), (118, 136)); s.wire((126, yl), (126, 136))
    s.rect(114, 136, 16, 7); s.text(122, 140.5, "D4 ESD", 6, "middle", True)
    s.text(132, 141, esd, 6)
    s.wire((122, 143), (122, 145)); s.gnd(122, 145)
    s.text(0, 155, "Kein Abschlusswiderstand: ein Diagnosegerät darf den Bus nicht terminieren. "
           "STB high = Standby, RXD meldet Busaktivität (Wake-up aus Deep-Sleep).", 6)


def sheet2():
    s = Sheet()
    # ---------- microSD ----------
    s.title(5, "microSD mit schaltbarer Versorgung")
    y = 20
    s.net(10, y, "+3V3", "end"); s.wire((10, y), (37, y)); s.dot(18, y); s.dot(28, y)
    s.res(18, y, 18, 38, "R6", "1M"); s.cap(28, y, 28, 38, "C10", "100n")
    s.wire((18, 38), (48, 38)); s.dot(28, 38); s.dot(48, 38)
    s.rect(40, 14, 16, 12, fill=colors.HexColor("#f4f4f4"))
    s.text(48, 12.8, "Q1", 7.5, "middle", True); s.text(48, 21, "P-FET", 6.5, "middle")
    s.text(48, 29.5 + 4, "AO3401A", 6, "start")
    s.text(41, y - 1, "S", 6); s.text(55, y - 1, "D", 6, "end"); s.text(49.5, 25, "G", 6)
    s.wire((37, y), (40, y)); s.wire((48, 26), (48, 38))
    s.res(48, 38, 48, 52, "R7", "47k"); s.net(48, 55, "SD_EN <- GP3 (low = Karte an)", "middle")
    s.text(18, 46, "Soft-Start ~5 ms", 5.5, "middle")
    s.wire((56, y), (117, y)); s.text(60, y - 1.2, "SD_VDD", 6, bold=True, color=NET)
    for x, ref, val in ((66, "C11", "10µ"), (76, "C12", "100n")):
        s.dot(x, y); s.cap(x, y, x, y + 14, ref, val); s.gnd(x, y + 14)
    s.dot(92, y); s.res(92, y, 92, 39, "R12", "47k"); s.wire((92, 39), (117, 39))
    s.dot(102, y); s.res(102, y, 102, 32, "R11", "47k"); s.wire((102, 32), (117, 32))
    j2 = s.ic(120, 14, 26, 58, "J2", "microSD DM3AT",
              left=(("VDD", 4, 6), ("DAT1", 8, 18), ("DAT2", 1, 25), ("CS/DAT3", 2, 32),
                    ("MOSI/CMD", 3, 39), ("CLK", 5, 46), ("MISO/DAT0", 7, 53)))
    # DAT1/DAT2 pins sit at y 32/39 of the sheet; re-route resistor ends
    for name, sig in (("CS/DAT3", "SD_CS <- GP10"), ("MOSI/CMD", "SD_MOSI <- GP7"),
                      ("CLK", "SD_CLK <- GP8"), ("MISO/DAT0", "SD_MISO -> GP9")):
        x, yy = j2[name]; s.wire((x, yy), (110, yy)); s.net(110, yy, sig, "end")
    s.wire((146, 66), (152, 66)); s.text(148, 64.5, "GND 6, 11", 5.5); s.gnd(152, 66)
    return s, j2


def sheet2_full():
    s, j2 = sheet2()
    # ---------- Zero + OBD ----------
    s.title(92, "ESP32-C5-Zero und OBD2-Stecker")
    names_l = ["5V", "GND", "3V3", "GP0", "GP1", "GP2", "GP3", "GP4", "GP5"]
    pins_r = {"GP6": 10, "GP7": 11, "GP8": 12, "GP9": 13, "GP10": 14, "TX": 18, "RX": 17}
    m1 = s.ic(58, 102, 30, 76, "M1", "Waveshare ESP32-C5-Zero",
              left=[(n, i + 1, 6 + 8 * i) for i, n in enumerate(names_l)],
              right=[(n, num, 6 + 8 * i) for i, (n, num) in enumerate(pins_r.items())])
    x, y = m1["5V"]; s.wire((x, y), (44, y)); s.diode(32, y, 44, y, "D3", "B5819W")
    s.wire((32, y), (20, y)); s.net(20, y, "+5V", "end")
    s.text(38, y + 5, "Buck <-> USB entkoppelt", 5.5, "middle")
    x, y = m1["GND"]; s.wire((x, y), (51, y), (51, y + 1)); s.gnd(51, y + 1)
    sig_l = {"3V3": "+3V3 (Ausgang Zero)", "GP0": "CAN_STB", "GP1": "VBAT_SENSE", "GP2": "frei",
             "GP3": "SD_EN", "GP4": "CAN_RX", "GP5": "CAN_TX"}
    for n, sig in sig_l.items():
        x, y = m1[n]; s.wire((x, y), (46, y)); s.net(46, y, sig, "end")
    sig_r = {"GP6": "frei", "GP7": "SD_MOSI", "GP8": "SD_CLK", "GP9": "SD_MISO", "GP10": "SD_CS",
             "TX": "frei", "RX": "frei"}
    for n, sig in sig_r.items():
        x, y = m1[n]; s.wire((x, y), (98, y)); s.net(98, y, sig)
    s.text(73, 186, "GP27 = RGB-LED auf dem Zero", 5.5, "middle")

    j1 = s.ic(146, 102, 22, 44, "J1", "OBD2 J1962 (Stecker)",
              left=(("4 GND", 4, 6), ("5 GND", 5, 14), ("6 CAN-H", 6, 22), ("14 CAN-L", 14, 30), ("16 +12V", 16, 38)))
    x4, y4 = j1["4 GND"]; x5, y5 = j1["5 GND"]
    s.wire((x4, y4), (136, y4), (136, y5)); s.wire((x5, y5), (136, y5)); s.dot(136, y5); s.gnd(136, y5)
    for n, sig in (("6 CAN-H", "CANH -> U2.7"), ("14 CAN-L", "CANL -> U2.6"), ("16 +12V", "VBAT -> F1")):
        x, y = j1[n]; s.wire((x, y), (138, y)); s.net(138, y, sig, "end")
    s.text(0, 200, "Blaue Namen sind Netze: gleicher Name = verbunden, auch zwischen den beiden Seiten. "
           "Pin-Nummern klein an den Anschlüssen.", 6)
    s.text(0, 205, "Pinbelegung des Zero aus dem Waveshare-Schaltplan, noch nicht am echten Modul geprüft.", 6)
    return s.d
