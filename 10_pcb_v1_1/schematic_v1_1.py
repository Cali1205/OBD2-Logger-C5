"""Schematic of OBD2-Logger C5 v1.1 as two reportlab Drawings, drawn by hand from fab/obd2logger_v1_1_netlist.txt.
Symbols and the unchanged parts come from ../1_pcb_v1/schematic.py. Used by make_guide.py."""
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "1_pcb_v1"))
from reportlab.graphics.shapes import String
from schematic import Sheet, NET, can, sheet2_full


def sheet1():
    s = Sheet()
    s.title(5, "Versorgung: OBD-12 V -> Schutz -> Buck 5,16 V")
    y = 22
    s.net(14, y, "OBD 16 (VBAT)", "end")
    s.res(14, y, 28, y, "F1", "PTC 0,5 A", fuse=True)
    s.wire((28, y), (64, y)); s.dot(34, y); s.dot(48, y); s.text(37, y - 1.2, "VBAT_F", 6, bold=True, color=NET)
    s.diode(34, 44, 34, y, "D5", "SMBJ26A", tvs=True); s.gnd(34, 44)
    s.res(48, y, 48, 36, "R4", "470k"); s.dot(48, 36)
    s.res(48, 36, 48, 50, "R5", "56k"); s.gnd(48, 50)
    s.wire((48, 36), (64, 36)); s.cap(58, 36, 58, 50, "C9", "100n"); s.gnd(58, 50); s.dot(58, 36)
    s.net(64, 36, "VBAT_SENSE"); s.text(65, 40, "-> GP1 (ADC)", 6)
    s.diode(64, y, 76, y, "D1", "SK26A"); s.text(70, y + 5, "Verpolschutz", 5.5, "middle")
    s.wire((76, y), (99, y)); s.dot(82, y); s.dot(91, y); s.text(77, y - 1.2, "VIN", 6, bold=True, color=NET)
    s.cap(82, y, 82, 36, "C1", "4,7µ"); s.gnd(82, 36)
    s.cap(91, y, 91, 36, "C2", "4,7µ"); s.gnd(91, 36); s.text(86.5, 46, "C1/C2: 50 V", 5.5, "middle")
    u1 = s.ic(102, 16, 24, 68, "U1", "TPS54560DDA",
              left=(("VIN", 2, 6), ("EN offen", 3, 18), ("RT/CLK", 4, 34), ("GND", "7, 9", 56)),
              right=(("BOOT", 1, 4), ("SW", 8, 12), ("FB", 5, 38), ("COMP", 6, 60)))
    x, yy = u1["RT/CLK"]; s.wire((x, yy), (90, yy)); s.res(90, yy, 90, yy + 14, "R8", "180k"); s.gnd(90, yy + 14)
    s.gnd(*u1["GND"]); s.text(97, 80, "9 = Metallfläche", 5.5, "end")
    bx, by = u1["BOOT"]; sx, sy = u1["SW"]
    s.wire((bx, by), (133, by)); s.cap(133, by, 133, sy, "C4", "100n")
    s.wire((sx, sy), (141, sy)); s.dot(133, sy); s.dot(141, sy)
    s.diode(141, 44, 141, sy, "D2", "SK26A"); s.gnd(141, 44)
    s.ind(141, sy, 149, sy, "L1", "22µH")
    s.wire((149, sy), (172, sy))
    for x, ref in ((149, "C3"), (157, "C5"), (165, "C6")):
        s.dot(x, sy); s.cap(x, sy, x, 41, ref, "22µ"); s.gnd(x, 41)
    s.dot(172, sy); s.wire((172, sy), (172, sy - 6)); s.net(172, sy - 7, "+5V", "end")
    fx, fy = u1["FB"]; s.wire((172, sy), (172, fy)); s.res(172, fy, 150, fy, "R2", "180k 1%")
    s.wire((fx, fy), (150, fy)); s.dot(134, fy); s.res(134, fy, 134, fy + 12, "R3", "33k 1%"); s.gnd(134, fy + 12)
    cx, cy = u1["COMP"]; s.wire((cx, cy), (150, cy)); s.dot(136, cy)
    s.cap(136, cy, 136, cy + 13, "C14", "100p"); s.gnd(136, cy + 13)
    s.res(150, cy, 150, cy + 11, "R9", "4,7k"); s.cap(150, cy + 11, 150, cy + 21, "C13", "22n"); s.gnd(150, cy + 21)
    s.text(0, 92, "Ausgang = 0,8 V x (1 + R2/R3) = 5,16 V;  Takt 538 kHz (R8)", 6)
    s.text(0, 97, "VBAT = U(GP1) x 9,39;  EN offen = Regler an (interner Pull-up)", 6)
    s.text(0, 102, "Messpunkte auf der Platine: 12V = VIN, 5V, 3V3, GND", 6)
    s.oy = 24
    can(s, "PESD1CAN")
    return s.d


def sheet2():
    d = sheet2_full()
    swap = {"AO3401A": "IRLML6402", "microSD DM3AT": "Molex 503398-1892", "10µ": "4,7µ", "B5819W": "SK26A"}
    for c in d.contents:                                     # values that differ from v1.0, some within "ref value" labels
        for old in [o for o in swap if isinstance(c, String) and o in c.text]:
            c.text = c.text.replace(old, swap.pop(old))
    assert not swap, swap
    return d
