# OBD2-Logger C5 – Trägerplatine für Waveshare ESP32-C5-Zero (v1.0)

CAN-Datenlogger als OBD2-Direktstecker: liest den Fahrzeug-CAN über die OBD-Buchse, puffert auf microSD und
überträgt per WLAN (2,4/5 GHz) oder BLE, sobald Heim-WLAN oder Handy in Reichweite sind.

**Stand: Entwurf, nicht gebaut und nicht gemessen.** KiCad-DRC ist sauber (0 Abstandsfehler, 0 offene Verbindungen),
eine zweite, unabhängige Prüfung bestätigt eine durchgehende Massefläche. Vor der Bestellung bitte die Punkte unter
„Vor dem Bestellen prüfen“ abarbeiten.

## Inhalt

| Pfad | Zweck |
|---|---|
| `obd2logger.kicad_pcb` / `.kicad_pro` | KiCad-7-Platine (2 Lagen, 40 × 40 mm, L-Form) |
| `fab/obd2logger_gerber.zip` | Gerber + Bohrdaten für den Fertiger |
| `fab/obd2logger_BOM_JLCPCB.csv`, `fab/obd2logger_CPL_JLCPCB.csv` | Stückliste und Bestückdaten (JLCPCB-Format, nur Vorderseite) |
| `fab/obd2logger_netlist.txt` | Netzliste (ersetzt den Schaltplan, siehe unten) |
| `fab/preview_*.png` | Ansichten beider Seiten |
| `enclosure/obd2logger_case.scad`, `case_lower.stl`, `case_upper.stl` | Gehäuse, parametrisch (OpenSCAD) |
| `gen_pcb.py`, `route_pcb.py`, `check_gnd.py`, `make_outputs.py` | Skripte, mit denen alles erzeugt wurde |
| `firmware/` | ESP-IDF-Projekt für den ID. Buzz (VW MEB), Upload nach InfluxDB 3 – siehe `firmware/README.md` |

Es gibt **keinen KiCad-Schaltplan** (`.kicad_sch`). Die Schaltung ist in `gen_pcb.py` als Netzliste definiert,
daraus wurde die Platine direkt erzeugt. Verdrahtet hat ein eigener Raster-Router (`route_pcb.py`), nicht KiCad.

## Schaltung

```
OBD 16 (+12 V) ─ F1 PTC 0,5 A ─┬─ D1 Schottky ─ VIN ─ U1 LMR16006X ─ L1 22 µH ─ +5V (5,16 V) ─ D3 ─ Zero „5V“
                               ├─ D5 TVS SMBJ33A → GND                              └─ U2 VCC
                               └─ R4 470k / R5 56k ─ GP1 (ADC, Faktor 9,39)
OBD 6 / 14 (CAN-H / CAN-L) ─ D4 ESD ─ U2 TJA1042T/3 ─ TXD GP5, RXD GP4, STB GP0   (VIO = 3V3 vom Zero)
microSD (SPI) ─ CLK GP8, MOSI GP7, MISO GP9, CS GP10; Versorgung über Q1 (P-FET), Gate über GP3 (low = ein)
OBD 4 / 5 ─ GND
```

- **Buck U1 (LMR16006X, 60 V, 0,6 A, Iq 28 µA):** R2 270k / R3 47k → 0,765 V × (1 + 270/47) = 5,16 V.
  Nach D3 liegen etwa 4,7–4,8 V am 5V-Pin des Zero; dessen eigener Regler macht daraus 3,3 V.
  D3 verhindert, dass USB und Bordnetz gegeneinander speisen – USB darf im Auto eingesteckt werden.
- **CAN:** TJA1042T/3 mit 5-V-Busseite und 3,3-V-Logik. STB hat einen internen Pull-up: schläft der ESP32, geht der
  Transceiver in Standby und zieht RXD bei Busaktivität auf low. GP4 ist ein LP-GPIO, damit Wake aus Deep-Sleep möglich.
  **Kein Abschlusswiderstand** – ein Diagnosegerät darf den Bus nicht terminieren.
- **microSD:** Versorgung schaltbar (R6 1M, R7 47k, C10 100n = Sanftanlauf ~5 ms). Pull-ups nur an DAT1/DAT2;
  für MISO/CS/MOSI die internen Pull-ups des ESP32 einschalten. Vor dem Abschalten der Karte die SPI-Pins auf low/hochohmig.
- **Frei:** GP2, GP6, RX, TX (alle als Lötaugen am Zero erreichbar). GP13/14 = USB.

### Pinbelegung ESP32-C5-Zero

| GPIO | Funktion | | GPIO | Funktion |
|---|---|---|---|---|
| GP0 | CAN_STB (high = Standby) | | GP7 | SD_MOSI |
| GP1 | VBAT_SENSE (ADC1_CH0) | | GP8 | SD_CLK |
| GP3 | SD_EN (low = Karte ein) | | GP9 | SD_MISO |
| GP4 | CAN_RX | | GP10 | SD_CS |
| GP5 | CAN_TX | | GP27 | RGB-LED (auf dem Zero) |

## Stückliste

SMD-Teile (vom Fertiger bestückt): siehe `fab/obd2logger_BOM_JLCPCB.csv` – 30 Bauteile, 24 Positionen.

Zusätzlich selbst zu beschaffen:

| Menge | Teil | Hinweis |
|---|---|---|
| 1 | Waveshare ESP32-C5-Zero | Variante ohne Stiftleisten (Castellated) flach auflöten; mit Stiftleisten geht auch |
| 1 | OBD2-Stecker J1962 Typ A, male, 16-polig, **gerade Lötfahnen** | Raster 4,0 mm, Reihenabstand 8,6 mm |
| 1 | microSD-Karte | „Industrial“/„High Endurance“, wegen Temperatur im Auto |
| 2 | Schraube 2,5 × 10 mm für Kunststoff | Gehäuse |
| 1 | Kabelbinder 2,5 mm | Nut am Gehäuse vorn |
| – | Kaptonband | zwischen Zero und Trägerplatine |

## Aufbau

1. Platine mit SMD-Bestückung bestellen (2 Lagen, 1,6 mm, Vorderseite bestücken).
2. Kaptonband auf die Zero-Seite kleben (Bereich unter dem Modul, Lötaugen frei lassen). Unter dem Zero liegen
   Durchkontaktierungen, das Modul hat unten Testpunkte – der Lötstopplack allein ist als Isolation zu wenig.
3. Zero auflöten: USB-Buchse zeigt zur Platinenkante, Antenne ragt über den Ausschnitt.
4. Am OBD-Stecker die fünf benötigten Lötfahnen (4, 5, 6, 14, 16) um ca. 20° nach innen biegen, die übrigen
   bündig abkneifen. Platine zwischen die beiden Reihen schieben (Kante ca. 1,5 mm hinter dem Steckerkörper):
   Pins 4/5/6 auf die Pads der Zero-Seite, 14/16 auf die Bestückungsseite. Verlöten.
5. Durchgang prüfen: OBD 16 → F1, OBD 4/5 → GND, kein Kurzschluss 16 ↔ 4. Erst am Labornetzteil (12 V,
   Strombegrenzung 100 mA) testen: +5V-Schiene ≈ 5,2 V.
6. Gehäuse: Stecker in die untere Schale legen (bei wenig Schulter mit 2K-Kleber sichern), obere Schale aufsetzen,
   verschrauben, Kabelbinder vorn.

Gehäusemaße ca. 45 × 56 × 22 mm, davon ragen etwa 54 mm aus der Buchse. Druck: beide Schalen mit der offenen
Seite nach oben, ohne Stützen; PETG oder ASA (PLA wird im Sommer im Auto weich). Helles/transluzentes Material
lässt die RGB-LED durchscheinen.

## Vor dem Bestellen prüfen

1. **Pinreihen des Zero.** Die Zuordnung stammt aus dem Waveshare-Schaltplan (Stiftleiste H1, Pin 1 = 5V … 18 = TXD)
   und der bei der Zero-Familie üblichen Anordnung (USB oben: links 5V, GND, 3V3, GP0…GP5; rechts TX, RX, USB, GP10…GP6).
   Das Pinout-Bild selbst konnte ich nicht auslesen. Bitte mit dem Aufdruck auf deinem Board gegen
   `fab/preview_B_zero_seite.png` vergleichen – eine vertauschte Reihe würde 5 V auf einen GPIO legen.
2. **OBD-Stecker.** Die Platine setzt nur das genormte Raster voraus. Das Gehäuse dagegen hängt von der Bauform
   deines Steckers ab: `rb_w`, `rb_h`, `rb_len`, `mp_w`, `mp_h` in der `.scad` nachmessen und anpassen.
   Die Voreinstellungen sind Schätzwerte.
3. **LCSC-Nummern.** Geprüft sind C87080 (LMR16006XDDCR), C132227 (TJA1042T/3/1J) und C114218 (DM3AT-SF-PEJM5).
   Die Nummern der Widerstände, Kondensatoren, B5819W und AO3401A stammen aus dem Gedächtnis; leere Felder
   (PTC, SMBJ33A, SS16, 22-µH-Drossel, NUP2105L, 270k) im JLCPCB-Katalog auswählen. Der BOM-Import zeigt das
   erkannte Teil an – dort gegenlesen.
4. **Bauteillage.** JLCPCB dreht manche Gehäuse anders als KiCad. Polung von D1–D5, U1, U2, Q1 in der
   Bestückvorschau kontrollieren.

## Grenzen des Entwurfs

- Eingangsschutz (PTC, TVS 33 V, 60-V-Regler) ist sinnvoll ausgelegt, aber nicht nach ISO 7637/16750 geprüft.
- Ruhestrom geschätzt 0,5–1 mA bei 12 V (Buck 28 µA, Spannungsteiler 23 µA, Transceiver ~10 µA, Rest: Zero mit
  RGB-LED und Regler). Nicht gemessen.
- Der microSD-Sockel ist nur bis −25 °C spezifiziert.
- Layout per Skript verdrahtet: elektrisch korrekt laut DRC, aber nicht EMV-optimiert. Leistungsnetze 0,4 mm,
  an wenigen Engstellen 0,2 mm (+5V, max. ~0,3 A – unkritisch).
- Nur CAN (ISO 15765, alle Pkw ab ca. 2008). Kein K-Line.
- Die Firmware (`firmware/`) ist ungebaut und am Fahrzeug ungetestet; Einzelheiten in `firmware/README.md`.

## Neu erzeugen

```
python3 route_pcb.py obd2logger 1 9     # Platzierung + Routing (Reihenfolge 9) + Masseflächen + DRC
python3 check_gnd.py                    # unabhängige Masseprüfung
python3 make_outputs.py                 # Gerber, BOM, CPL, Netzliste
```
