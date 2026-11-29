"""Wiring diagram of the simple sniffer (ESP32-C5-Zero + MCP2515 module) as SVG.  python gen_schaltplan.py
Pins follow 3_firmware/main/board.h (PIN_MCP_CS 6, SD/SPI 7/8/9, PIN_MCP_INT 12)."""

W, H = 1260, 760
out = []
def add(s): out.append(s)
def line(x1, y1, x2, y2, cls="w"): add(f'<line x1="{x1}" y1="{y1}" x2="{x2}" y2="{y2}" class="{cls}"/>')
def text(x, y, s, cls="t", anchor="start"): add(f'<text x="{x}" y="{y}" class="{cls}" text-anchor="{anchor}">{s}</text>')
def dot(x, y): add(f'<circle cx="{x}" cy="{y}" r="4" class="dot"/>')
def box(x, y, w, h, title, sub=""):
    add(f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="8" class="box"/>')
    text(x + w / 2, y + 26, title, "h", "middle")
    if sub: text(x + w / 2, y + 46, sub, "s", "middle")
def gnd(x, y):                       # ground symbol hanging below (x, y)
    line(x, y, x, y + 12)
    for i, half in enumerate((12, 8, 4)): line(x - half, y + 12 + 4 * i, x + half, y + 12 + 4 * i, "g")
def res_h(x1, x2, y, label):         # horizontal resistor, IEC rectangle centred between x1 and x2
    c = (x1 + x2) / 2
    line(x1, y, c - 22, y); line(c + 22, y, x2, y)
    add(f'<rect x="{c - 22}" y="{y - 8}" width="44" height="16" class="res"/>')
    text(c, y - 13, label, "s", "middle")
def res_v(x, y1, y2, label):
    c = (y1 + y2) / 2
    line(x, y1, x, c - 18); line(x, c + 18, x, y2)
    add(f'<rect x="{x - 8}" y="{c - 18}" width="16" height="36" class="res"/>')
    text(x + 14, c + 5, label, "s")
def pin(x, y, label, side):          # pin label inside a box edge at (x, y)
    text(x + (10 if side == "l" else -10), y + 5, label, "p", "start" if side == "l" else "end")
    add(f'<circle cx="{x}" cy="{y}" r="3.5" class="pin"/>')

# --- OBD plug
ox = 70
box(ox, 110, 190, 380, "OBD2-Stecker", "an der freien Y-Kabel-Buchse")
for y, n, lab in ((170, 16, "+12 V Dauerplus"), (300, 6, "CAN-H"), (340, 14, "CAN-L"), (410, 4, "Masse"), (440, 5, "Signalmasse")):
    pin(ox + 190, y, f"Pin {n}  {lab}", "r")
text(ox + 95, 205, "frei lassen (USB-Versorgung)", "n", "middle")
line(ox + 190, 410, ox + 220, 410); line(ox + 190, 440, ox + 220, 440); line(ox + 220, 410, ox + 220, 440); dot(ox + 220, 410)
gnd(ox + 220, 440)

# --- MCP2515 module
mx, mw = 400, 230
box(mx, 110, mw, 470, "MCP2515-Modul", "MCP2515 + TJA1050, Quarz 8 MHz")
pin(mx, 300, "H (Klemme)", "l"); pin(mx, 340, "L (Klemme)", "l")
text(mx + 16, 390, "Jumper J1 OFFEN", "warn"); text(mx + 16, 408, "(kein 120 Ω – das Auto", "n"); text(mx + 16, 424, "terminiert selbst)", "n")
line(ox + 190, 300, mx, 300); line(ox + 190, 340, mx, 340)
rows = {"CS": 175, "SI": 220, "SCK": 265, "SO": 320, "INT": 410, "VCC": 505, "GND": 550}
for k, y in rows.items(): pin(mx + mw, y, k, "r")

# --- ESP32-C5-Zero
zx, zw = 900, 200
box(zx, 110, zw, 470, "ESP32-C5-Zero", "Waveshare")
zero = {"CS": "GP6", "SI": "GP7", "SCK": "GP8", "SO": "GP9", "INT": "RX (GP12)", "VCC": "5V", "GND": "GND"}
for k, y in rows.items(): pin(zx, y, zero[k], "l")
add(f'<rect x="{zx + zw - 6}" y="320" width="22" height="60" rx="5" class="usb"/>')
text(zx + zw + 26, 345, "USB-C", "p"); text(zx + zw + 26, 365, "Auto-USB,", "n"); text(zx + zw + 26, 381, "Powerbank", "n"); text(zx + zw + 26, 397, "oder Laptop", "n")

a, b = mx + mw, zx
for k in ("CS", "SI", "SCK", "VCC", "GND"): line(a, rows[k], b, rows[k])
text(a + 20, rows["VCC"] - 8, "5 V vom USB für den TJA1050", "n")
dot(a + 40, rows["GND"]); gnd(a + 40, rows["GND"])

# SO and INT are 5-V outputs of the module: divide down to 3.3 V
for k, rs, rp in (("SO", "1 kΩ", "2 kΩ"), ("INT", "10 kΩ", "20 kΩ")):
    y = rows[k]; node = a + 150
    res_h(a, node, y, rs); line(node, y, b, y); dot(node, y)
    res_v(node, y, y + 52, rp); gnd(node, y + 52)
text(a + 95, rows["SO"] - 30, "Spannungsteiler 5 V → 3,3 V", "n", "middle")

# --- notes
nx, ny = 70, 620
add(f'<rect x="{nx}" y="{ny}" width="1030" height="120" rx="8" class="opt"/>')
text(nx + 16, ny + 26, "Alle Massesymbole sind miteinander verbunden (OBD Pin 4/5, Modul GND, Zero GND, Fußpunkte der Teiler).", "t")
text(nx + 16, ny + 52, "Option ohne USB: OBD Pin 16 → Sicherung 1 A → Step-down (Mini360/MP1584, vorher ohne Last auf 5,0 V) → Schottky SS14 → Zero 5V.", "t")
text(nx + 16, ny + 74, "Dann den USB-Stecker nur mit dieser Diode zusätzlich einstecken. Pin 16 ist Dauerplus: der Sniffer schläft nicht, nach der Sitzung abziehen.", "t")
text(nx + 16, ny + 100, "Firmware: sdkconfig.defaults;sdkconfig.mcp2515;sdkconfig.sniff  –  Quarz 16 MHz? In sdkconfig.mcp2515 CONFIG_LOGGER_MCP2515_OSC_MHZ=16.", "t")

text(70, 60, "OBD2-Sniffer – einfacher Aufbau mit MCP2515-Modul", "title")
text(70, 86, "Verdrahtungsplan · Pins aus 3_firmware/main/board.h · Reihenfolge der Modul-Stiftleiste laut Aufdruck, hier logisch sortiert", "s")

style = """
svg{background:#fff;font-family:'Segoe UI',Arial,sans-serif}
.w{stroke:#1a1a1a;stroke-width:2.2;fill:none}.g{stroke:#1a1a1a;stroke-width:2.2}
.box{fill:#f4f7fb;stroke:#34495e;stroke-width:2}.res{fill:#fff;stroke:#1a1a1a;stroke-width:2.2}
.usb{fill:#c9ced6;stroke:#555}.opt{fill:#fffbea;stroke:#c9a227;stroke-dasharray:6 4}
.dot{fill:#1a1a1a}.pin{fill:#fff;stroke:#1a1a1a;stroke-width:2}
.title{font-size:24px;font-weight:700}.h{font-size:17px;font-weight:700}.t{font-size:14px}.s{font-size:13px;fill:#555}
.p{font-size:14px;font-weight:600}.n{font-size:12.5px;fill:#555}.warn{font-size:14px;font-weight:700;fill:#c0392b}
"""
svg = f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" viewBox="0 0 {W} {H}"><style>{style}</style>' + "".join(out) + "</svg>"
open("schaltplan.svg", "w", encoding="utf-8").write(svg)
print("schaltplan.svg written")
