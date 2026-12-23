"""Printable hand-assembly guide (A4 PDF) for OBD2-Logger C5 v1.1, with schematic and a 1:1 fit check.
Usage: python make_guide.py   (needs reportlab, pillow)"""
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
import schematic_v1_1 as schematic

PCB = Path(__file__).resolve().parent
FAB = PCB / "fab"
OUT = PCB / "Loetanleitung_v1_1.pdf"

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

board = sexp((PCB / "obd2logger_v1_1.kicad_pcb").read_text(encoding="utf-8"))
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
    ref = next(c[2] for c in n if isinstance(c, list) and c[:2] == ["property", "Reference"])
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
        off = child(child(p, "drill") or [], "offset")       # slot-like pads of the Zero: the copper is not centred on the hole
        ox, oy = (float(off[1]), float(off[2])) if off else (0.0, 0.0)
        pads.append((p[1], fx + px * c + py * s + ox, fy - px * s + py * c + oy, w, h, "F.Cu" in layers or "*.Cu" in layers,
                     "B.Cu" in layers or "*.Cu" in layers))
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
        for num, px, py, w, h, front, _ in f["pads"]:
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

def fit_check(back=False):
    """bare board at exactly 1:1; back = seen from the Zero side (mirrored)"""
    d = Drawing(42 * mm, 42 * mm); d.hAlign = "CENTER"
    X = lambda x: ((40 - x if back else x) + 1) * mm
    Y = lambda y: (41 - y) * mm
    def r(x0, y0, x1, y1, **k):
        d.add(Rect(min(X(x0), X(x1)), Y(y1), abs(x1 - x0) * mm, (y1 - y0) * mm, **k))
    d.add(Polygon([v for x, y in outline for v in (X(x), Y(y))], fillColor=None, strokeColor=colors.black, strokeWidth=0.6))
    for f in FP.values():
        for num, px, py, w, h, front, rear in f["pads"]:
            if rear if back else front:
                r(px - w / 2, py - h / 2, px + w / 2, py + h / 2, fillColor=colors.HexColor("#bbbbbb"), strokeColor=colors.black, strokeWidth=0.2)
    body = dict(fillColor=None, strokeColor=PIN1, strokeWidth=0.4, strokeDashArray=[2, 1.5])
    if back:
        r(12, 21, 40, 39, **body)                              # ESP32-C5-Zero, 28 x 18 mm
    else:
        r(25.45, 0.82, 39.5, 13.92, **body)                    # microSD socket
        r(30.9, 26.5, 37.1, 32.7, **body)                      # L1
    return d

def ruler():
    d = Drawing(102 * mm, 8 * mm); d.hAlign = "CENTER"
    for i in range(101):
        d.add(Rect((1 + i) * mm, 0, 0.1, (5 if i % 10 == 0 else 2.5) * mm, fillColor=colors.black, strokeColor=None))
        if i % 10 == 0:
            d.add(String((1 + i) * mm, 5.6 * mm, str(i), fontName="Helvetica", fontSize=6, textAnchor="middle"))
    return d

# ---------- parts ----------
BOM = list(csv.DictReader(open(FAB / "obd2logger_v1_1_BOM_Reichelt.csv", encoding="utf-8-sig"), delimiter=";"))
bom = {d.strip(): r for r in BOM for d in r["Designator"].split(",")}

def pkg(fp):
    return {"C_0805_2012Metric": "0805", "R_0805_2012Metric": "0805", "C_1206_3216Metric": "1206",
            "SOIC-8_3.9x4.9mm_P1.27mm": "SO-8", "TI_SO-PowerPAD-8": "SO-8 + Pad", "D_SMA": "SMA", "D_SMB": "SMB",
            "Fuse_1812_4532Metric": "1812", "L_Fastron_242418FPS": "6 × 6 mm",
            "microSD_Molex_503398-1892": "Molex"}.get(fp, fp)

HINT = {"U1": "Punkt = Pin 1 auf roten Punkt. <b>Metallfläche unten mitlöten!</b>", "U2": "Punkt/Kerbe = Pin 1 auf roten Punkt",
        "Q1": "passt nur in einer Lage", "D4": "passt nur in einer Lage",
        "D1": "Strich zum roten Punkt", "D2": "Strich zum roten Punkt", "D3": "Strich zum roten Punkt", "D5": "Strich zum roten Punkt",
        "R2": "<b>180k</b> – nicht mit R3 vertauschen", "R3": "<b>33k</b> – nicht mit R2 vertauschen", "R8": "<b>180k</b>, wie R2",
        "R4": "<b>470k</b>", "R5": "<b>56k</b>", "R6": "<b>1M</b>", "R9": "<b>4,7k</b>",
        "C12": "Name nicht aufgedruckt: rechts neben C11, über R11", "C13": "Name steht rechts unterhalb",
        "C14": "nur 100 pF, nicht mit 100 nF verwechseln",
        "L1": "beliebig herum, siehe oben", "F1": "beliebig herum", "J2": "Öffnung zur rechten Platinenkante",
        "C1": "50 V!", "C2": "50 V!", "C11": "nur 4,7 µF, nicht 22 µF"}
POLAR = {"U1", "U2", "Q1", "D1", "D2", "D3", "D4", "D5"}

STEPS = [
    ("A", "ICs und SOT-23", ["U1", "U2", "Q1", "D4"],
     "<b>U1 zuerst.</b> Einen Eck-Pin heften, ausrichten, alle Pins löten. Dann die Platine umdrehen: Durch das 1,7-mm-Loch auf der "
     "Rückseite Flussmittel geben, mit heißer Spitze die Metallfläche des Chips erwärmen und Lot einfließen lassen. Ohne diese "
     "Verbindung fehlen Masse und Kühlung. Überstehendes Lot flach abnehmen, dort liegt später der Zero auf."),
    ("B", "Widerstände und Kondensatoren 0805", ["R2", "R3", "R4", "R5", "R6", "R7", "R8", "R9", "R11", "R12", "C7", "C8", "C9", "C10", "C12", "C13"],
     "Keine Polung. Kondensatoren sind nicht beschriftet: Tüten einzeln öffnen. C4 und C14 noch <b>nicht</b> bestücken, sie stehen neben L1."),
    ("C", "Spule L1", ["L1"],
     "Die Kontakte liegen <b>unter</b> der Spule, der Kolben erreicht nur die Pad-Enden oben und unten. Deshalb kommt L1 vor seinen Nachbarn. "
     "Beide Pads dünn und gleichmäßig verzinnen, Flussmittel darauf, Spule auflegen und andrücken, dann die Pad-Enden "
     "erwärmen, bis sie absackt. Mit Heißluft geht es leichter. Danach Durchgang von Pad zu Pad messen (unter 1 Ohm)."),
    ("D", "Restliche Kondensatoren", ["C4", "C14", "C1", "C2", "C11", "C3", "C5", "C6"],
     "Keine Polung. Drei Teile haben 4,7 µF / 50 V (C1, C2, C11), drei haben 22 µF / 10 V (C3, C5, C6). Beide Sorten sehen fast gleich aus: "
     "Ein 10-V-Typ an C1 oder C2 geht an 12 V kaputt."),
    ("E", "Dioden", ["D1", "D2", "D3", "D5"],
     "<b>Polung!</b> Der Strich auf dem Bauteil (Kathode) zeigt zum roten Punkt. D1, D2 und D3 sind gleich, D5 ist größer."),
    ("F", "Sicherung und Kartenbuchse", ["F1", "J2"],
     "Die acht Kontakte von J2 liegen vorn an der Kartenöffnung frei und sind mit feiner Spitze erreichbar: erst zwei Gehäuselaschen heften, "
     "Lage prüfen, dann die Kontakte, dann alle Laschen. Wenig Hitze, der Kunststoff schmilzt. Die kupferfreie Fläche unter der Buchse ist Absicht."),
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
        data.append(["", r, Paragraph(b["Value"], T), pkg(b["Footprint"]), Paragraph(HINT.get(r, ""), T)])
    data[0][0] = ""
    return grid(data, [8 * mm, 13 * mm, 36 * mm, 24 * mm, FULL - 81 * mm])

# ---------- content ----------
s = []
s += [Paragraph("OBD2-Logger C5 v1.1 – Bauanleitung", H1),
      Paragraph("Trägerplatine 40 × 40 mm (L-Form) für Waveshare ESP32-C5-Zero · von Hand lötbar · Teile von Reichelt · "
                "Stand: Entwurf, noch nicht gebaut und nicht gemessen", S), Spacer(1, 2 * mm),
      Paragraph("Das ist neu gegenüber v1.0", H2),
      grid([["", "v1.0", "v1.1"],
            ["Kleinste Teile", "0603, TSOT-23-6", "0805, SO-8, SOT-23"],
            ["5-V-Versorgung", "0,6 A", "etwa 1,5 A (Reserve für WLAN-Spitzen)"],
            ["Überspannungsschutz", "klemmt über 50 V", "klemmt bei 42 V, unterhalb der 50-V-Kondensatoren"],
            ["Aufdruck", "keine Bauteilnamen", "Namen, Pin-1- und Kathodenmarken"],
            ["Messpunkte", "keine", "12V, 5V, 3V3, GND"],
            ["Unter den OBD-Lötfahnen", "Massefläche, Kapton nötig", "kein fremdes Kupfer"],
            ["Größe, Gehäuse, Firmware, Pins", Paragraph("–", T), "unverändert"]], [48 * mm, 50 * mm, FULL - 98 * mm]),
      Paragraph("Bauteilseite", H2),
      Table([[img("preview_F_component_side.png", 84 * mm), img("preview_F_empty_board.png", 84 * mm)],
             [Paragraph("bestückt (F1, L1 und J2 ohne 3D-Modell)", C), Paragraph("leer: auch die Namen, die später verdeckt sind", C)]],
            colWidths=[87 * mm, 87 * mm]),
      Paragraph("Werkzeug und Material", H2),
      grid([["", "Was", "Wozu"],
            ["", "Lötkolben mit feiner und mit Meißelspitze, 0,5 mm Lot", "Pins fein; L1, F1, Stecker mit viel Wärme"],
            ["", "Flussmittel (Gel), Entlötlitze, Pinzette, Lupe", "Brücken, Kontrolle"],
            ["", "Heißluft (empfohlen, nicht zwingend)", "Spule L1"],
            ["", "Multimeter, Labornetzteil mit Strombegrenzung", "erster Test mit 12 V / 100 mA"],
            ["", "Kapton-Band", "zwischen Zero und Platine"]],
           [8 * mm, 92 * mm, FULL - 100 * mm]),
      PageBreak()]

s += [Paragraph("Vor dem Bestellen – Passprobe im Maßstab 1:1", H2),
      Paragraph("Diese Seite mit <b>100 % / „Tatsächliche Größe“</b> drucken, nicht „An Seite anpassen“. Zuerst das Lineal nachmessen: "
                "Die Strecke 0–100 muss genau 100 mm lang sein.", P), Spacer(1, 3 * mm), ruler(), Spacer(1, 6 * mm),
      Table([[fit_check(), fit_check(True)],
             [Paragraph("Bauteilseite: Kartenbuchse (oben rechts), L1", C), Paragraph("Rückseite: ESP32-C5-Zero", C)]], colWidths=[87 * mm, 87 * mm]),
      Spacer(1, 4 * mm),
      Paragraph("Grau = Lötflächen, rot gestrichelt = Umriss des Bauteils.", C), Spacer(1, 3 * mm),
      checklist(["Lineal auf dem Ausdruck stimmt.",
                 "<b>microSD-Buchse</b> aufgelegt: Alle 8 Kontakte und die Gehäuselaschen treffen ihre Flächen, die Kartenöffnung zeigt zur rechten "
                 "Platinenkante. (Die Originalzeichnung von Molex lag nicht vor, die Maße stammen aus vier veröffentlichten Platinen.)",
                 "<b>ESP32-C5-Zero</b> aufgelegt, USB-Buchse zur Platinenkante: Alle 18 Kontakte liegen auf ihren Flächen.",
                 "Beschriftung des Zero Pin für Pin mit Schritt H verglichen.",
                 "<b>L1</b> aufgelegt: An den Pad-Enden oben und unten bleibt etwas Lötfläche frei.",
                 "Lötfahnen des OBD-Steckers liegen im Raster der großen Pads (4 mm)."]),
      Spacer(1, 3 * mm),
      box("Erst wenn alles passt, Platinen bestellen: Datei <b>fab/obd2logger_v1_1_gerber.zip</b>, 2 Lagen, 1,6 mm, 40 × 40 mm. "
          "Ältere Kopien dieser Datei nicht verwenden.", BLUE), PageBreak()]

data = [["", "Stk.", "Reichelt-Artikel", "Wert", "Gehäuse", "Bezeichnung"]]
for r in BOM:
    data.append(["", r["Qty"], Paragraph(r["Reichelt article"], T), Paragraph(r["Value"], T), pkg(r["Footprint"]), Paragraph(r["Designator"], T)])
s += [Paragraph("Einkaufsliste Reichelt", H2),
      Paragraph(f"{sum(int(r['Qty']) for r in BOM)} Teile für <b>eine</b> Platine. Lieferbar am 22./23.12.2026, L1 und der Widerstand R6 (1M) nur in begrenzter Menge. "
                "Ersatz bei Widerständen: jeder 0805 mit 1 %. Bei Kondensatoren: gleicher Wert, gleiche oder höhere Spannung, gleiches Material (X7R, bei C14 NP0).", P),
      Spacer(1, 2 * mm), grid(data, [8 * mm, 10 * mm, 48 * mm, 28 * mm, 30 * mm, FULL - 124 * mm]), Spacer(1, 3 * mm),
      Paragraph("Nicht bei Reichelt", H2),
      checklist(["Waveshare ESP32-C5-Zero (Version ohne Stiftleisten)", "OBD2-Stecker J1962 Typ A, männlich, 16 Pins, <b>gerade Lötfahnen</b>",
                 "microSD-Karte, „Industrial“ oder „High Endurance“ (Temperatur im Auto)"]), PageBreak(),
      Paragraph("Schaltplan (1/2)", H2), schematic.sheet1(), PageBreak(),
      Paragraph("Schaltplan (2/2)", H2), schematic.sheet2(), PageBreak()]

s += [Paragraph("So funktionieren die Lagepläne", H2),
      Paragraph("Das aktuelle Bauteil ist <font color='#e67e22'><b>orange</b></font>, schon Bestücktes blau. Ein "
                "<font color='#c0392b'><b>roter Punkt</b></font> markiert Pin 1 oder die Kathode. Ansicht immer von der Bauteilseite.", P)]
done = []
for key, title, refs, note in STEPS:
    s.append(KeepTogether([
        Paragraph(f"Schritt {key} – {title}", H2),
        Paragraph(note, P), Spacer(1, 2 * mm),
        board_view(refs, POLAR, show_done=done, scale=2.9),
        Spacer(1, 2 * mm), part_table(refs)]))
    done = done + refs
    s.append(PageBreak())

s += [Paragraph("Schritt G – Stromversorgung prüfen (noch ohne Zero!)", H2),
      Paragraph("Jetzt lassen sich Fehler im Schaltregler finden, ohne das Funkmodul zu riskieren. Plus an das große Pad <b>16</b> "
                "(Bauteilseite, neben F1), Minus an <b>4 GND</b> oder <b>5 GND</b> (Rückseite). Gemessen wird an den Messpunkten, im Bild orange.", P),
      Spacer(1, 2 * mm),
      board_view([], (), extra_pads={("J1", "16"), ("TP1", "1"), ("TP2", "1"), ("TP3", "1"), ("TP4", "1")}, show_done=done, scale=2.9),
      Paragraph("Messpunkte von oben nach unten: GND, 3V3, 5V, 12V", C), Spacer(1, 2 * mm),
      box("<b>Strombegrenzung 100 mA ist Pflicht.</b> Ein Kurzschluss auf der 5-V-Seite wird nicht sicher abgeschaltet: "
          "Der Regler begrenzt erst bei etwa 7 A, und die Sicherung F1 löst dabei womöglich nicht aus.", RED), Spacer(1, 2 * mm),
      checklist(["Mit der Lupe: keine Brücken an U1, U2, Q1 und J2. Metallfläche von U1 durch das Loch verlötet.",
                 "Kein Durchgang zwischen <b>12V</b> und GND, <b>5V</b> und GND, <b>3V3</b> und GND.",
                 "12 V mit Strombegrenzung 100 mA einschalten.",
                 "Stromaufnahme (sollte unter etwa 1 mA liegen): _________ mA",
                 "Messpunkt <b>12V</b>: etwa 11,5–12 V: _________ V",
                 "Messpunkt <b>5V</b>: 5,0–5,3 V: _________ V &nbsp; (3V3 bleibt ohne Zero spannungslos)",
                 "Etwa 1 V statt 5 V? R2 und R3 sind vertauscht. Keine Spannung? Lage und Lötstellen von U1, L1, D1 prüfen. <b>Nicht weitermachen</b>, bis es stimmt."]),
      PageBreak()]

s += [Paragraph("Schritt H – ESP32-C5-Zero auflöten (Rückseite)", H2),
      box("<b>WICHTIG:</b> Die Zuordnung der Zero-Pads stammt aus dem Waveshare-Schaltplan und wurde "
          "<b>noch nie an einem echten Modul geprüft</b>. Vergleiche die Beschriftung auf deinem Zero Pin für Pin "
          "mit Bild und Tabelle. Ist eine Reihe vertauscht, liegen 5 V auf einem GPIO.", RED),
      Spacer(1, 2 * mm), Table([[img("preview_B_zero_side.png", 95 * mm)]], colWidths=[FULL], style=[("ALIGN", (0, 0), (-1, -1), "CENTER")]),
      Spacer(1, 2 * mm),
      grid([["Reihe", "Pads von links nach rechts (USB-Seite links)"],
            ["oben", "TX · RX · USB_N · USB_P · GP10 · GP9 · GP8 · GP7 · GP6"],
            ["unten", "5V (eckiges Pad) · GND · 3V3 · GP0 · GP1 · GP2 · GP3 · GP4 · GP5"]], [18 * mm, FULL - 18 * mm]),
      Spacer(1, 2 * mm),
      checklist(["Pinbelegung auf dem Zero mit der Tabelle verglichen – <b>stimmt</b>.",
                 "Lot im Loch unter U1 steht nicht über.",
                 "Kapton-Band auf die ganze Fläche unter dem Zero, die 18 Pads bleiben frei.",
                 "USB-Buchse zur Platinenkante („&lt; USB“), Antenne zur Aussparung.",
                 "Ein Eck-Pad heften, Lage prüfen, diagonal gegenüber heften, dann alle 18 Pads.",
                 "Mit der Lupe auf Brücken geprüft, besonders 5V / GND / 3V3."]),
      PageBreak()]

s += [Paragraph("Schritt I – OBD2-Stecker", H2),
      grid([["OBD-Pin", "Signal", "Platinenseite"],
            ["4", "GND (Fahrzeugmasse)", "Rückseite (Zero-Seite), Druck „4 GND“"],
            ["5", "GND (Signalmasse)", "Rückseite, Druck „5 GND“"],
            ["6", "CAN-H", "Rückseite, Druck „6 CAN-H“"],
            ["14", "CAN-L", "Bauteilseite, Druck „14“"],
            ["16", "+12 V Batterie, ungesichert", "Bauteilseite, Druck „16“, neben F1"],
            ["übrige 11", "–", "bündig abkneifen, dort laufen Leiterbahnen"]], [20 * mm, 50 * mm, FULL - 70 * mm]),
      Spacer(1, 2 * mm),
      checklist(["Die 11 unbenutzten Lötfahnen bündig abgekniffen.",
                 "Lötfahnen 4, 5, 6, 14 und 16 etwa 20° nach innen gebogen und so gekürzt, dass sie <b>nicht über ihr Pad hinausragen</b> "
                 "(höchstens 8,5 mm ab Platinenkante).",
                 "Platine zwischen die Stiftreihen geschoben, Kante etwa 1,5 mm hinter dem Steckerkörper.",
                 "4 / 5 / 6 auf der Rückseite, 14 / 16 auf der Bauteilseite verlötet (viel Wärme).",
                 "<b>Kein</b> Durchgang von Pin 16, 14 und 6 zu GND (Pin 4)."]),
      Paragraph("Schritt J – Gesamttest, bevor es ins Auto geht", H2),
      checklist(["Labornetzteil 12 V an Pin 16 (+) und Pin 4 (–). Erst mit 100 mA Begrenzung einschalten, "
                 "ohne Auffälligkeiten auf 500 mA erhöhen (WLAN braucht mehr als 100 mA).",
                 "Messpunkt 5V: 5,0–5,3 V: _________ V · Messpunkt 3V3: etwa 3,3 V: _________ V",
                 "Firmware über USB geflasht (dieselbe wie für v1.0), microSD eingesteckt, App verbindet sich.",
                 "Stromaufnahme aktiv: _________ mA · im Deep-Sleep: _________ mA",
                 "U1 und L1 werden höchstens handwarm.",
                 "Erst jetzt: Gehäuse, dann Test im Auto."]),
      Paragraph("Grenzen der Platine", H2),
      Paragraph("• Nur für 12-V-Fahrzeuge. Starthilfe mit 24 V hält sie aus, dauerhaft 28 V nicht.<br/>"
                "• F1 trägt bei 70 °C nur noch etwa 0,33 A statt 0,5 A.<br/>"
                "• Im Stand braucht v1.1 rechnerisch rund 0,1 mA mehr als v1.0.<br/>"
                "• Nur über USB versorgt hat der CAN-Chip keine 5 V: CAN funktioniert dann nicht, auch wenn die Firmware einen CAN-Treiber meldet.", P)]

def footer(canvas, doc):
    canvas.saveState(); canvas.setFont("Helvetica", 7.5); canvas.setFillColor(colors.grey)
    canvas.drawString(18 * mm, 10 * mm, "OBD2-Logger C5 v1.1 – Bauanleitung")
    canvas.drawRightString(192 * mm, 10 * mm, f"Seite {doc.page}")
    canvas.restoreState()

assert sorted(done) == sorted(bom), "steps and parts list differ"
SimpleDocTemplate(str(OUT), pagesize=A4, leftMargin=18 * mm, rightMargin=18 * mm, topMargin=14 * mm,
                  bottomMargin=16 * mm, title="OBD2-Logger C5 v1.1 – Bauanleitung").build(s, onFirstPage=footer, onLaterPages=footer)
print(OUT)
