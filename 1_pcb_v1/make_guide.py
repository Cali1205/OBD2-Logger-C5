"""Printable hand-assembly guide (A4 PDF) for OBD2-Logger C5 v1.0.
Usage: python make_guide.py <path to 1_pcb_v1>"""
import csv, math, re, sys
from pathlib import Path
from reportlab.lib.pagesizes import A4
from reportlab.lib.units import mm
from reportlab.lib import colors
from reportlab.lib.styles import getSampleStyleSheet, ParagraphStyle
from reportlab.platypus import (SimpleDocTemplate, Paragraph, Spacer, Image, Table,
                                TableStyle, PageBreak, KeepTogether)
from reportlab.graphics.shapes import Drawing, Rect, Circle, String, Polygon
from PIL import Image as PILImage
sys.path.insert(0, str(Path(__file__).parent))
import schematic

PCB = Path(sys.argv[1])
FAB = PCB / "fab"
OUT = PCB / "Loetanleitung_v1.pdf"

# ---------- board data ----------
def sexp(text):
    tok = re.findall(r'\(|\)|"(?:[^"\\]|\\.)*"|[^\s()]+', text)
    stack = [[]]
    for t in tok:
        if t == "(":
            stack.append([])
        elif t == ")":
            x = stack.pop(); stack[-1].append(x)
        else:
            stack[-1].append(t.strip('"'))
    return stack[0][0]

def child(node, key):
    return next((c for c in node if isinstance(c, list) and c and c[0] == key), None)

board = sexp((PCB / "obd2logger.kicad_pcb").read_text(encoding="utf-8"))
edges = [(float(child(n, "start")[1]), float(child(n, "start")[2]), float(child(n, "end")[1]), float(child(n, "end")[2]))
         for n in board if isinstance(n, list) and n[0] == "gr_line" and child(n, "layer")[1] == "Edge.Cuts"]

rest = edges[1:]; outline = [edges[0][:2], edges[0][2:]]
while rest:
    e = next(e for e in rest if outline[-1] in (e[:2], e[2:]))
    rest.remove(e); outline.append(e[2:] if outline[-1] == e[:2] else e[:2])
outline.pop()

FP = {}  # ref -> dict(x, y, pads=[(num, x, y, w, h, front)])
for n in board:
    if not (isinstance(n, list) and n[0] == "footprint"):
        continue
    at = child(n, "at"); fx, fy = float(at[1]), float(at[2]); fr = float(at[3]) if len(at) > 3 else 0.0
    ref = next(c[2] for c in n if isinstance(c, list) and c[:2] == ["fp_text", "reference"])
    c, s = math.cos(math.radians(fr)), math.sin(math.radians(fr))
    pads = []
    for p in n:
        if not (isinstance(p, list) and p[0] == "pad"):
            continue
        pa = child(p, "at"); px, py = float(pa[1]), float(pa[2]); pr = float(pa[3]) if len(pa) > 3 else 0.0
        w, h = float(child(p, "size")[1]), float(child(p, "size")[2])
        if round(pr) % 180 == 90:
            w, h = h, w
        layers = child(p, "layers")[1:]
        front = "F.Cu" in layers or "*.Cu" in layers
        pads.append((p[1], fx + px * c + py * s, fy - px * s + py * c, w, h, front))
    FP[ref] = dict(x=fx, y=fy, pads=pads)

# ---------- drawing ----------
S_MM = 2.6  # drawing scale (mm on paper per mm on board)
HL = colors.HexColor("#e67e22")
PIN1 = colors.HexColor("#c0392b")

def board_view(highlight, pin1=(), extra_pads=(), scale=S_MM, show_done=()):
    xs = [p[1] for f in FP.values() for p in f["pads"] if p[5]] + [0, 40]
    x0, x1 = min(0, min(xs) - 4), max(xs) + 3
    W, H = (x1 - x0) * scale * mm, (40 + 2) * scale * mm
    d = Drawing(W, H); d.hAlign = "CENTER"
    X = lambda x: (x - x0) * scale * mm
    Y = lambda y: H - (y + 1) * scale * mm
    d.add(Polygon([v for x, y in outline for v in (X(x), Y(y))], fillColor=None, strokeColor=colors.black, strokeWidth=1.2))
    labels = []
    for ref, f in FP.items():
        hot = ref in highlight
        done = ref in show_done
        for num, px, py, w, h, front in f["pads"]:
            if not front:
                continue
            isx = (ref, num) in extra_pads
            col = HL if (hot or isx) else (colors.HexColor("#9fb7d6") if done else colors.HexColor("#d9d9d9"))
            d.add(Rect(X(px - w / 2), Y(py + h / 2), w * scale * mm, h * scale * mm,
                       fillColor=col, strokeColor=colors.HexColor("#555555") if (hot or isx) else colors.HexColor("#aaaaaa"), strokeWidth=0.4))
            if hot and ref in pin1 and num == "1":
                d.add(Circle(X(px), Y(py), 1.15 * mm, fillColor=PIN1, strokeColor=colors.white, strokeWidth=0.5))
        if hot:
            fp = [p for p in f["pads"] if p[5]]
            left = min(p[1] - p[3] / 2 for p in fp); cy = sum(p[2] for p in fp) / len(fp)
            w = len(ref) * 1.75 * mm
            lx, ly = X(left) - 1 * mm, Y(cy) - 1.1 * mm
            # left of the part, but centred on it if the tag would touch another highlighted part (then it is ambiguous)
            if any(X(p[1] - p[3] / 2) < lx + 1 * mm and X(p[1] + p[3] / 2) > lx - w - 1 * mm
                   and Y(p[2] + p[4] / 2) < ly + 3.2 * mm and Y(p[2] - p[4] / 2) > ly - 0.6 * mm
                   for o in highlight if o != ref for p in FP[o]["pads"] if p[5]):
                right = max(p[1] + p[3] / 2 for p in fp)
                lx = (X(left) + X(right) + w) / 2
            labels.append((lx, ly, ref))
    for x, y, ref in labels:  # label left of the part, on a white tag so neighbours stay readable
        w = len(ref) * 1.75 * mm
        d.add(Rect(x - w - 0.4 * mm, y - 0.6 * mm, w + 0.8 * mm, 3.8 * mm, fillColor=colors.white, strokeColor=None))
        d.add(String(x, y, ref, fontName="Helvetica-Bold", fontSize=8.5, textAnchor="end", fillColor=colors.black))
    return d

# ---------- parts ----------
bom = {}
for r in csv.DictReader(open(FAB / "obd2logger_BOM_JLCPCB.csv", encoding="utf-8")):
    for d in r["Designator"].split(","):
        bom[d.strip()] = r

def pkg(fp):
    return {"C_0603_1608Metric": "0603", "R_0603_1608Metric": "0603", "C_0805_2012Metric": "0805",
            "C_1206_3216Metric": "1206", "SOIC-8_3.9x4.9mm_P1.27mm": "SOIC-8", "TSOT-23-6": "TSOT-23-6",
            "SOT-23": "SOT-23", "D_SOD-123": "SOD-123", "D_SMA": "SMA", "D_SMB": "SMB",
            "Fuse_1812_4532Metric": "1812", "L_Sunlord_SWPA5040S": "5040",
            "microSD_HC_Hirose_DM3AT-SF-PEJM5": "Hirose DM3AT"}.get(fp, fp)

HINT = {"U2": "Punkt/Kerbe = Pin 1 auf roten Punkt", "U1": "Punkt = Pin 1 auf roten Punkt",
        "Q1": "Pin 1 (G) auf roten Punkt", "D4": "Pin 1 auf roten Punkt",
        "D1": "Kathodenstrich zum roten Punkt", "D3": "Kathodenstrich zum roten Punkt",
        "D2": "Kathodenstrich zum roten Punkt", "D5": "Kathodenstrich zum roten Punkt",
        "R2": "<b>270k</b> – nicht mit 47k verwechseln", "R3": "<b>47k</b>", "R4": "<b>470k</b>", "R5": "<b>56k</b>",
        "J2": "Kontakte zuerst, dann Gehäuselaschen; wenig Hitze", "L1": "viel Masse – Kolben heiß, Flussmittel",
        "F1": "beliebig herum", "C1": "50 V!", "C2": "50 V!"}
POLAR = {"U1", "U2", "Q1", "D1", "D2", "D3", "D4", "D5"}

STEPS = [
    ("A", "ICs und SOT-23", ["U2", "U1", "Q1", "D4"],
     "Feine Pins zuerst, solange drumherum noch Platz ist. Ein Eck-Pin heften, ausrichten, dann den Rest. "
     "Brücken mit Entlötlitze und Flussmittel entfernen."),
    ("B", "Widerstände und Kondensatoren 0603", ["R2", "R3", "R4", "R5", "R6", "R7", "R11", "R12", "C4", "C7", "C8", "C9", "C10", "C12"],
     "Keine Polung. Die Widerstände sind nicht beschriftet – Streifen einzeln abschneiden und erst direkt vor dem Löten öffnen."),
    ("C", "Kondensatoren 0805 / 1206", ["C5", "C6", "C11", "C1", "C2"],
     "Keine Polung. C1/C2 liegen an 12 V: 50-V-Typen verwenden."),
    ("D", "Dioden", ["D1", "D3", "D2", "D5"],
     "<b>Polung!</b> Der Kathodenstrich auf dem Bauteil zeigt zum roten Punkt (Pad 1)."),
    ("E", "Große Teile", ["L1", "F1", "J2"],
     "Diese Pads hängen an großen Kupferflächen: Kolben auf 350–380 °C, reichlich Flussmittel, notfalls von unten vorwärmen. "
     "Die microSD-Buchse zuletzt, ihr Kunststoff verträgt wenig Hitze."),
]

# ---------- styles ----------
ss = getSampleStyleSheet()
H1 = ParagraphStyle("h1", parent=ss["Title"], fontSize=20, spaceAfter=2)
H2 = ParagraphStyle("h2", parent=ss["Heading2"], fontSize=13, spaceBefore=6, spaceAfter=3)
P = ParagraphStyle("p", parent=ss["BodyText"], fontSize=10, leading=13)
S = ParagraphStyle("s", parent=P, fontSize=8, leading=10, textColor=colors.grey)
C = ParagraphStyle("c", parent=P, fontSize=8, leading=10, alignment=1)
T = ParagraphStyle("t", parent=P, fontSize=8.5, leading=10.5)
RED, BLUE = colors.HexColor("#c0392b"), colors.HexColor("#2c6fbb")
FULL = 174 * mm

def img(name, width):
    w, h = PILImage.open(FAB / name).size
    return Image(str(FAB / name), width=width, height=width * h / w)

def box(text, color):
    t = Table([[Paragraph(text, P)]], colWidths=[FULL])
    t.setStyle(TableStyle([("BOX", (0, 0), (-1, -1), 1.2, color),
                           ("BACKGROUND", (0, 0), (-1, -1), colors.Color(*color.rgb(), alpha=0.08)),
                           ("LEFTPADDING", (0, 0), (-1, -1), 6), ("TOPPADDING", (0, 0), (-1, -1), 5),
                           ("BOTTOMPADDING", (0, 0), (-1, -1), 5)]))
    return t

def tick_style(n, col=0):
    return [("BOX", (col, r), (col, r), 0.8, colors.black) for r in range(n)]

def checklist(items):
    t = Table([["", Paragraph(i, P)] for i in items], colWidths=[7 * mm, FULL - 7 * mm])
    t.setStyle(TableStyle([("VALIGN", (0, 0), (-1, -1), "TOP"), ("BOTTOMPADDING", (0, 0), (-1, -1), 4)]
                          + tick_style(len(items))))
    return t

def grid(data, widths, ticks=False):
    t = Table(data, colWidths=widths, repeatRows=1)
    st = [("GRID", (0, 0), (-1, -1), 0.4, colors.grey), ("BACKGROUND", (0, 0), (-1, 0), colors.HexColor("#e8e8e8")),
          ("FONTSIZE", (0, 0), (-1, -1), 8.5), ("VALIGN", (0, 0), (-1, -1), "MIDDLE"),
          ("TOPPADDING", (0, 0), (-1, -1), 2), ("BOTTOMPADDING", (0, 0), (-1, -1), 2)]
    t.setStyle(TableStyle(st))
    return t

def part_table(refs):
    data = [["✓", "Bez.", "Wert", "Gehäuse", "Hinweis"]]
    for r in refs:
        b = bom[r]
        data.append(["", r, Paragraph(b["Comment"], T), pkg(b["Footprint"]), Paragraph(HINT.get(r, ""), T)])
    data[0][0] = ""
    return grid(data, [8 * mm, 13 * mm, 36 * mm, 24 * mm, FULL - 81 * mm])

# ---------- content ----------
s = []
s += [Paragraph("OBD2-Logger C5 v1.0 – Lötanleitung (Handbestückung)", H1),
      Paragraph("Trägerplatine 40 × 40 mm (L-Form) für Waveshare ESP32-C5-Zero · alle Teile von Hand · "
                "Stand: Design, erstes Muster", S), Spacer(1, 3 * mm)]

s += [Paragraph("Werkzeug und Material", H2),
      grid([["", "Was", "Wozu"],
            ["", "Lötkolben mit feiner Spitze + Meißelspitze, 0,5 mm Lot", "0603/SOIC fein, L1/F1/J2 mit viel Wärme"],
            ["", "Flussmittel (Gel), Entlötlitze, Pinzette, Lupe", "Brücken, Kontrolle"],
            ["", "Multimeter", "Durchgang, Spannungen"],
            ["", "Labornetzteil mit Strombegrenzung", "erster Test mit 12 V / 100 mA"],
            ["", "Kapton-Band", "zwischen Zero und Platine, unter den Lötfahnen des Steckers"],
            ["", Paragraph("Waveshare ESP32-C5-Zero, OBD2-Stecker J1962 male (gerade Lötfahnen)", T), "kommen zuletzt"]],
           [8 * mm, 96 * mm, FULL - 104 * mm]),
      Spacer(1, 3 * mm),
      Paragraph("Reihenfolge", H2),
      Paragraph("Von flach nach hoch, von fein nach grob: erst die SMD-Teile auf der Bauteilseite (Schritte A–E), "
                "dann die Stromversorgung <b>ohne</b> Zero prüfen (F), dann Zero (G) und OBD-Stecker (H), "
                "zum Schluss der Gesamttest (I). In den Lageplänen ist das aktuelle Bauteil <font color='#e67e22'><b>orange</b></font>, "
                "schon Bestücktes blau, ein <font color='#c0392b'><b>roter Punkt</b></font> markiert Pin 1 bzw. die Kathode. "
                "Ansicht jeweils von der Bauteilseite (Seite mit microSD-Buchse).", P),
      Spacer(1, 3 * mm),
      box("<b>Bauteile im Zweifel nachmessen.</b> Widerstände und Kondensatoren sind nicht bedruckt. "
          "Gemischte Gurte erst beim jeweiligen Schritt öffnen. Ein falscher Rückkopplungswiderstand (R2/R3) "
          "ändert die 5-V-Spannung, die später am Zero anliegt.", BLUE),
      Spacer(1, 3 * mm),
      Paragraph("Übersicht Bauteilseite", H2),
      Table([[img("preview_F_assembly.png", 100 * mm)]], colWidths=[FULL]),
      PageBreak(),
      Paragraph("Schaltplan (1/2)", H2), schematic.sheet1(), PageBreak(),
      Paragraph("Schaltplan (2/2)", H2), schematic.sheet2_full(), PageBreak()]

done = []
for key, title, refs, note in STEPS:
    s.append(KeepTogether([
        Paragraph(f"Schritt {key} – {title}", H2),
        Paragraph(note, P), Spacer(1, 2 * mm),
        board_view(refs, POLAR, show_done=done, scale=3.3),
        Spacer(1, 2 * mm), part_table(refs)]))
    done = done + refs
    s.append(PageBreak() if key in ("A", "B", "C", "D", "E") else Spacer(1, 4 * mm))

s += [Paragraph("Schritt F – Stromversorgung prüfen (noch ohne Zero!)", H2),
      Paragraph("Jetzt ist der Moment, Fehler im Schaltregler zu finden, ohne das Funkmodul zu riskieren. "
                "12 V mit Klemmen an das große Pad <b>OBD 16</b> (Bauteilseite, „16 +12V“) und an "
                "<b>OBD 4 oder 5</b> (Zero-Seite, „4 GND“) anlegen. Messpunkte im Lageplan orange.", P),
      Spacer(1, 2 * mm),
      board_view(["L1", "D3"], (), extra_pads={("J1", "16")}, show_done=done, scale=3.3),
      checklist(["Sichtprüfung mit Lupe: keine Brücken an U1, U2, Q1.",
                 "Kein Kurzschluss zwischen OBD 16 und GND (Multimeter, Durchgangsprüfer).",
                 "Labornetzteil 12 V, Strombegrenzung <b>100 mA</b>, einschalten.",
                 "Stromaufnahme ohne Zero (sollte unter ca. 1 mA liegen): _________ mA",
                 "+5V an L1 (Seite zu C5/C6): ca. 5,2 V gemessen: _________ V",
                 "Hinter D3 (zum Zero-5V-Pad): ca. 4,7–4,8 V gemessen: _________ V",
                 "Spannung stimmt nicht? R2/R3 und Lage von U1 prüfen, <b>nicht weitermachen</b>."]),
      PageBreak()]

s += [Paragraph("Schritt G – ESP32-C5-Zero auflöten (Rückseite)", H2),
      box("<b>WICHTIG:</b> Die Zuordnung der Zero-Pads stammt aus dem Waveshare-Schaltplan und wurde "
          "<b>noch nie an einem echten Modul geprüft</b>. Vergleiche die Beschriftung auf deinem Zero Pin für Pin "
          "mit dem Bild und der Tabelle. Ist eine Reihe vertauscht, liegen 5 V auf einem GPIO.", RED),
      Spacer(1, 2 * mm),
      Table([[img("preview_B_silkscreen.png", 84 * mm), img("preview_B_zero_side.png", 84 * mm)],
             [Paragraph("Bestückungsdruck Rückseite (Zero-Seite)", C), Paragraph("Pads und Leiterbahnen Rückseite", C)]],
            colWidths=[87 * mm, 87 * mm]),
      Spacer(1, 2 * mm),
      grid([["Reihe", "Pads von links nach rechts (USB-Seite links)"],
            ["oben", "TX · RX · USB_N · USB_P · GP10 · GP9 · GP8 · GP7 · GP6"],
            ["unten", "5V (eckiges Pad) · GND · 3V3 · GP0 · GP1 · GP2 · GP3 · GP4 · GP5"]],
           [18 * mm, FULL - 18 * mm]),
      Spacer(1, 2 * mm),
      checklist(["Pinbelegung auf dem Zero mit der Tabelle verglichen – <b>stimmt</b>.",
                 "Kapton-Band auf die Fläche unter dem Zero, die 18 Pads bleiben frei "
                 "(unter dem Zero liegen Vias, das Modul hat unten Testpunkte).",
                 "Ausrichtung: USB-Buchse zur Platinenkante („&lt; USB“), Antenne über die Aussparung („ANT &gt;“).",
                 "Ein Eck-Pad heften, Lage prüfen, diagonal gegenüber heften, dann alle 18 Pads.",
                 "Mit Lupe auf Brücken geprüft, besonders 5V / GND / 3V3."]),
      PageBreak()]

s += [Paragraph("Schritt H – OBD2-Stecker", H2),
      grid([["OBD-Pin", "Signal", "Platinenseite"],
            ["4", "GND (Fahrzeugmasse)", "Rückseite (Zero-Seite), großes Pad oben, Druck „4 GND“"],
            ["5", "GND (Signalmasse)", "Rückseite, großes Pad oben, Druck „5 GND“"],
            ["6", "CAN-H", "Rückseite, großes Pad oben, Druck „6 CAN-H“"],
            ["14", "CAN-L", "Bauteilseite, großes Pad oben, Druck „14 CAN-L“"],
            ["16", "+12 V Batterie", "Bauteilseite, großes Pad neben F1, Druck „16 +12V“"],
            ["übrige", "–", "bündig abkneifen"]],
           [20 * mm, 40 * mm, FULL - 60 * mm]),
      Spacer(1, 2 * mm),
      box("<b>Kurzschlussgefahr:</b> Zwischen Platinenkante und Pad liegt unter den Lötfahnen Massefläche, nur durch Lötstopplack getrennt. "
          "Pin 16 führt ungesicherte Batteriespannung: Ein Kratzer im Lack wäre ein Kurzschluss <b>vor</b> der Sicherung F1. "
          "Deshalb isolieren, bevor der Stecker aufgesetzt wird.", RED),
      Spacer(1, 2 * mm),
      checklist(["Kapton-Band auf den Streifen zwischen Platinenkante und Pad geklebt: Pin <b>16</b> und 14 (Bauteilseite), Pin 6 (Rückseite). "
                 "Die Pads selbst bleiben frei.",
                 "Lötfahnen 4, 5, 6, 14 und 16 ca. 20° nach innen gebogen, alle anderen bündig abgeknipst.",
                 "Platine zwischen die beiden Stiftreihen geschoben, Kante ca. 1,5 mm hinter dem Steckerkörper.",
                 "4 / 5 / 6 auf der Rückseite, 14 / 16 auf der Bauteilseite verlötet (viel Wärme, große Pads).",
                 "Multimeter: <b>kein</b> Durchgang von Pin 16, 14 und 6 zu GND (Pin 4)."])]

s += [Paragraph("Schritt I – Gesamttest, bevor es ins Auto geht", H2),
      checklist(["Durchgang OBD 16 zu F1, OBD 4 und OBD 5 zu GND.",
                 "<b>Kein</b> Kurzschluss zwischen OBD 16 und OBD 4.",
                 "Labornetzteil 12 V an Pin 16 / Pin 4, Strombegrenzung 100 mA.",
                 "Am 5V-Pad des Zero ca. 4,7–4,8 V: _________ V · am 3V3-Pad ca. 3,3 V: _________ V",
                 "Stromaufnahme aktiv: _________ mA · im Deep-Sleep: _________ mA",
                 "microSD eingesteckt, Firmware über USB geflasht, RGB-LED leuchtet, App verbindet sich.",
                 "Erst jetzt: Gehäuse, dann Test im Auto."])]

# shopping / tick list
data = [["✓", "Bez.", "Wert", "Gehäuse", "Hersteller-Nr.", "LCSC"]]
for r in csv.DictReader(open(FAB / "obd2logger_BOM_JLCPCB.csv", encoding="utf-8")):
    data.append(["", Paragraph(r["Designator"].replace(",", ", "), T), Paragraph(r["Comment"], T),
                 pkg(r["Footprint"]), Paragraph(r["MPN"], T), r["LCSC Part #"] or "–"])
data[0][0] = ""
s += [PageBreak(), Paragraph("Anhang – Teileliste zum Abhaken", H2),
      Paragraph("30 SMD-Teile, dazu ESP32-C5-Zero, OBD2-Stecker und microSD-Karte. "
                "Leere LCSC-Felder: Teil noch nicht festgelegt, gleichwertigen Typ nehmen.", P), Spacer(1, 2 * mm),
      grid(data, [8 * mm, 22 * mm, 34 * mm, 22 * mm, 66 * mm, 22 * mm])]

def footer(canvas, doc):
    canvas.saveState(); canvas.setFont("Helvetica", 7.5); canvas.setFillColor(colors.grey)
    canvas.drawString(18 * mm, 10 * mm, "OBD2-Logger C5 v1.0 – Lötanleitung")
    canvas.drawRightString(192 * mm, 10 * mm, f"Seite {doc.page}")
    canvas.restoreState()

SimpleDocTemplate(str(OUT), pagesize=A4, leftMargin=18 * mm, rightMargin=18 * mm, topMargin=14 * mm,
                  bottomMargin=16 * mm, title="OBD2-Logger C5 v1.0 – Lötanleitung").build(s, onFirstPage=footer, onLaterPages=footer)
print(OUT)
