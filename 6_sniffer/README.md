# OBD2-Sniffer – einfacher Aufbau (ESP32-C5-Zero + MCP2515-Modul)

Hört über ein OBD-Y-Kabel mit, was ein anderes Diagnosegerät (OBDeleven) mit dem Auto spricht.
Bedienung und Firmware: `../3_firmware/README.md`, Abschnitt „Sniffer“.

**Stand:** Firmware gebaut (`../3_firmware/build-sniff-mcp/`), Gehäuse auf Kollision geprüft, nichts davon
an echter Hardware ausprobiert. Die Platinenmaße im Gehäuse sind Schätzwerte – **vor dem Drucken nachmessen**.

| Datei | Inhalt |
|---|---|
| `schaltplan.svg` / `.png` | Verdrahtungsplan (erzeugt mit `python gen_schaltplan.py`) |
| `sniffer_druckplatte.3mf` | Wanne und Deckel nebeneinander, in Bambu Studio öffnen |
| `sniffer_base.stl`, `sniffer_lid.stl` | dieselben Teile einzeln |
| `sniffer_case.scad` | parametrische Quelle (OpenSCAD) |
| `vorschau_offen.png`, `vorschau_druckplatte.png` | Ansichten |

## Teile

- Waveshare ESP32-C5-Zero
- MCP2515-Modul (blau, MCP2515 + TJA1050). Quarz ablesen: 8 MHz ist voreingestellt
- OBD2-Stecker (männlich) mit offenem Kabel, mindestens 4 Adern, Ø ≤ 6,5 mm
- Widerstände 1 kΩ, 2 kΩ, 10 kΩ, 20 kΩ (je 1), Schrumpfschlauch
- 2 Schrauben M2,5 × 10 (Kunststoff-/Blechschraube), Schaumklebeband, 1 Kabelbinder 2,5 mm
- optional microSD-Modul (3,3 V, ohne Pegelwandler) – ohne Karte zeichnet nur das Handy auf

![Verdrahtung](schaltplan.png)

## Verdrahtung

| Von | Nach |
|---|---|
| OBD Pin 6 (CAN-H) | Modul Klemme H |
| OBD Pin 14 (CAN-L) | Modul Klemme L |
| OBD Pin 4 + 5 | GND (Zero) |
| OBD Pin 16 | frei, isolieren |
| Modul VCC | Zero 5V |
| Modul GND | Zero GND |
| Modul CS | GP6 |
| Modul SI | GP7 |
| Modul SCK | GP8 |
| Modul SO | 1 kΩ → GP9, und GP9 → 2 kΩ → GND |
| Modul INT | 10 kΩ → RX (GP12), und RX → 20 kΩ → GND |

- **Jumper J1 am Modul abziehen.** Der Bus ist im Auto schon abgeschlossen.
- Die Teiler sind nötig, weil das Modul mit 5 V läuft und der ESP an seinen Eingängen nur 3,3 V verträgt.
  In die Gegenrichtung (SI, SCK, CS) liegen 3,3 V knapp unter der Spezifikation des MCP2515; das läuft fast
  immer, siehe `../4_prototyp_steckbrett/README.md`, Weg B.
- Drähte **anlöten** statt Dupont-Stecker: hält im Auto, und die Widerstände sitzen ohnehin im Draht. Das
  Gehäuse ist dafür ausgelegt (Innenhöhe 22 mm). Mit senkrechten Dupont-Buchsen `h_in = 32` setzen.
- Versorgung über USB-C am Zero (Auto-USB, Powerbank, Laptop).

## Gehäuse drucken (Bambu Lab A1)

Außenmaß etwa 101 × 34 × 26 mm. Die Teile liegen schon richtig auf der Platte: Wanne offen nach oben,
Deckel mit der Oberseite aufs Bett (die vertiefte Schrift druckt sauber auf dem Bett).

- **PETG**, Düse 0,4 mm, Schicht 0,2 mm, 3 Wände, 15 % Füllung, ohne Stützen.
  PLA reicht für den Test am Tisch, wird aber im Sommer im Auto weich.
- Vorher nachmessen und oben in `sniffer_case.scad` eintragen: `m_l`, `m_w` (Modul), `z_l`, `z_w`
  (Zero), `cable_d` (OBD-Kabel). Prüfen, ob die vier Niederhalter im Deckel auf Bauteile des Moduls treffen
  (`m_hole`: Abstand zu den Befestigungslöchern). Dann neu exportieren:

```
openscad -D 'part="plate"' -o sniffer_druckplatte.3mf sniffer_case.scad
openscad -D 'part="base"'  -o sniffer_base.stl sniffer_case.scad
openscad -D 'part="lid"'   -o sniffer_lid.stl  sniffer_case.scad
```

## Zusammenbau

1. Kabel durch das Loch an der Stirnseite, mit Kabelbinder am Steg dahinter festziehen.
2. Modul mit Schaumklebeband in die linke Tasche (Schraubklemme zum Kabel), Zero in die rechte
   (USB-C zur Öffnung, gegen den Anschlag schieben).
3. Deckel aufsetzen, zwei Schrauben. Das Lichtloch im Deckel sitzt über der RGB-LED:
   grün = Verkehr auf dem Bus, blau = still mit Karte, rot = still ohne Karte.

## Flashen

```
cd ../3_firmware
idf.py -B build-sniff-mcp -p <port> flash
```

Neu bauen (nach Änderungen):
`idf.py -B build-sniff-mcp -D SDKCONFIG=build-sniff-mcp/sdkconfig -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.mcp2515;sdkconfig.sniff" build`

Im Auto: Y-Kabel an die OBD-Buchse, OBDeleven an die eine Buchse, Sniffer an die andere. Handy ins WLAN
`OBD2-Sniff` (Passwort `obd2sniff`), `http://192.168.4.1`. Ohne Karte am Ende **„Aufnahme speichern“**
drücken; die Datei lässt sich später über „Dateien öffnen“ wieder ansehen.
