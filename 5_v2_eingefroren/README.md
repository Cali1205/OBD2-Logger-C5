# OBD2-Logger C5 – Version 2 (GNSS und LTE/eSIM optional)

Eine Platine, vier Bestückungsvarianten. GNSS und Mobilfunk sind voneinander unabhängig;
die Basis entspricht elektrisch der v1 (bis auf die unten genannte Pin-Änderung).

| Variante | Dateien in `fab/` | zusätzlich bestückt |
|---|---|---|
| base | `*_BOM_base.csv`, `*_CPL_base.csv` | – (30 Bauteile) |
| gps  | `*_gps.csv`  | + L76K, U.FL, 5 Kleinteile (37) |
| lte  | `*_lte.csv`  | + SARA-R510S, 2. Abwärtswandler, eSIM-Platz, U.FL, Pegelwandler (52) |
| full | `*_full.csv` | beides (59) |

Die Gerberdaten (`obd2logger_v2_gerber.zip`) sind für alle Varianten identisch.

## Abmessungen

| | v1 | v2 |
|---|---|---|
| Platine | 40 × 40 mm, 2 Lagen | 40 × 45,5 mm, 4 Lagen |
| Gehäuse außen | 45 × 56 × 22 mm | 45 × 61,5 × 22 mm |

Breite und Dicke sind unverändert, die Länge wächst um 5,5 mm. Möglich ist das nur, weil
beide Seiten bestückt sind und das Modem unter dem ESP32-C5-Zero sitzt.

## Aufbau

- **F.Cu** (KiCad-Vorderseite = Unterseite des Dongles, OBD-Pins 9–16): Schutzbeschaltung, CAN,
  microSD, LTE-Modem (unter dem Zero), eSIM-Chip, Pufferkondensatoren, U.FL für LTE.
- **In1.Cu**: durchgehende Massefläche.
- **In2.Cu**: Versorgung und lange Signalwege.
- **B.Cu** (Oberseite, OBD-Pins 1–8): ESP32-C5-Zero, beide Abwärtswandler, GNSS-Modul mit U.FL,
  Pegelwandler.

Der Zero wird in v2 **flach über seine Kastellation aufgelötet** (SMD-Pads, keine Bohrungen),
Stiftleisten sind nicht mehr möglich – der Platz darunter gehört dem Modem.
Falls die Unterseite deines Zero offene Testpads hat: ein Stück Kaptonband unterlegen.

## Pinbelegung ESP32-C5-Zero

| Pin | v1 | v2 |
|---|---|---|
| GP0 | CAN_STB | **MDM_PWRKEY** (High = PWR_ON des Modems wird auf Masse gezogen) |
| GP1 | VBAT_SENSE | VBAT_SENSE |
| GP2 | – | **MDM_EN** (High = Modem-Wandler an; 100 k nach Masse) |
| GP3 | SD_EN | **PERI_EN** (Low = microSD + GNSS versorgt **und** CAN aktiv) |
| GP4 / GP5 | CAN_RX / CAN_TX | unverändert |
| GP6 | – | **GNSS_TX** (NMEA vom L76K, 9600 Bd, nur Empfang) |
| GP7–GP10 | SD MOSI / CLK / MISO / CS | unverändert |
| TX (GP11) | – | **UART zum Modem** (ESP sendet) |
| RX (GP12) | – | **UART vom Modem** |

Folge für die Firmware: `CAN_STB` und `SD_EN` sind zu einem Signal verschmolzen (beide waren
ohnehin gleichzeitig aktiv). Die Konsole muss auf USB-Serial-JTAG liegen, weil UART0 jetzt
zum Modem führt. GP2 und GP7 sind Strapping-Pins des C5; beide liegen beim Start auf einem
unkritischen Pegel, das sollte beim ersten Muster trotzdem geprüft werden.

## Option GNSS

- Quectel **L76KB-A58** (LCSC C2916234), 10,1 × 9,7 mm, Versorgung über die geschaltete
  3,3-V-Schiene `VPERI`, `V_BCKP` dauerhaft an 3,3 V (Warmstart nach dem Aufwachen).
- Antenne **extern über U.FL** (J4). L3/R16 speisen eine aktive Antenne aus `VDD_RF`;
  für eine passive Antenne beide weglassen.
- Nur die Senderichtung des Moduls ist verdrahtet (kein freier Pin für Kommandos an das Modul).
- Das Modul hat Lötflächen am Rand und lässt sich **von Hand nachrüsten**.

## Option LTE / eSIM

- u-blox **SARA-R510S-01B** (LTE-M / NB-IoT, 16 × 26 × 2,2 mm), UART mit 1,8 V.
  Pegelwandler mit drei BSS138; bei ausgeschaltetem Modem sind die Leitungen getrennt.
  RTS und DTR liegen fest auf Masse (Betrieb ohne Flusskontrolle: `AT&K0`).
- Eigener Abwärtswandler (U3, LMR16006) auf **3,7 V**, über `MDM_EN` geschaltet und im
  Schlaf aus. 2 × 100 µF direkt am Modem für die Sendespitzen (laut Datenblatt max. 395 mA).
- **SIM: nur MFF2-Lötchip (U6)**, Belegung nach ETSI TS 102 671 (1 GND, 3 I/O, 6 CLK, 7 RST,
  8 VCC). Ein Halter für Steck-SIM hat in dieser Baugröße keinen Platz.
- Antenne über U.FL (J3), Leiterbahn 0,35 mm ≈ 50 Ω auf dem Lagenaufbau JLC04161H-7628.
- Einschalten: `MDM_EN` High → 100 ms warten → `MDM_PWRKEY` 1–2 s High → nach einigen
  Sekunden antwortet das Modem auf `AT` (115200 Bd).
- Das LGA-Modul ist **nicht** von Hand lötbar – diese Option muss der Fertiger bestücken.

## Bestellung bei JLCPCB

- 4 Lagen, 1,6 mm, Lagenaufbau **JLC04161H-7628** (für die 50-Ω-Bahnen), Vias abgedeckt.
- **Beidseitige Bestückung** (Standard-PCBA). Die CPL-Dateien enthalten `Top`/`Bottom`;
  die Drehlage der Unterseite in der JLCPCB-Vorschau kontrollieren.
- Nicht aus dem JLCPCB-Lager: SARA-R510S (LCSC C5276608 war bei der Recherche nicht
  lieferbar → „Global Sourcing“ oder beistellen), der eSIM-Chip (immer beistellen oder später
  auflöten lassen), ggf. U.FL-Buchsen.
- Von Hand: ESP32-C5-Zero, OBD-Stecker, optional GNSS-Modul.

## Gehäuse

`enclosure/obd2logger_v2_case.scad` – wie v1, 5,5 mm länger, Schlitz in der Rückwand für das
Kabel der GNSS-Antenne (`gnss_slot`). Die LTE-Antenne (selbstklebende Flex-Antenne mit
U.FL-Kabel) passt in den freien Raum neben dem Zero bzw. an die Rückwand.
Die Steckermaße sind weiterhin Schätzwerte und müssen nachgemessen werden.

## Stand der Prüfung

Geprüft: Design-Rule-Check ohne elektrische Fehler und ohne offene Verbindungen,
Masse zusammenhängend (`check_gnd.py`), Pinbelegung SARA-R5 und MFF2 gegen Datenblätter.

Nicht geprüft / Risiken:

1. Nichts davon ist gebaut. Die Firmware kennt weder Modem noch GNSS noch die neue Pinbelegung.
2. Lage der Zero-Pins stammt wie in v1 aus Schaltplan und Familienkonvention – vor dem
   Bestellen mit dem Aufdruck des Moduls vergleichen.
3. L76K: Pins 5 und 18 (WAKE_UP/SET bzw. je nach Datenblattstand anders benannt) sind offen
   gelassen; im aktuellen Hardware-Design-Dokument gegenprüfen.
4. LCSC-Nummern der neuen Kleinteile (0402-Widerstände, 100 µF, BSS138, 47 nH) sind nicht
   eingetragen oder nicht verifiziert – JLCPCB schlägt beim BOM-Abgleich Teile vor.
5. Funk: eine LTE-Antenne in einem 45-mm-Gehäuse im Fußraum ist bei 800 MHz ein Kompromiss;
   kein Anpassnetzwerk vorgesehen. GNSS-Empfang im Fußraum nur mit abgesetzter Antenne.
6. Die Wandler sitzen 10–15 mm neben dem GNSS-Modul; Störungen sind möglich.
7. BSS138 bei 1,8 V Gate-Spannung arbeitet nahe der Schwellspannung – üblich, aber bei
   115200 Bd am Muster nachmessen.

## Neu erzeugen

```
/usr/bin/python3 route_pcb.py obd2logger_v2 1 0     # Platzierung + Routing + DRC (Ordnung 0)
/usr/bin/python3 check_gnd.py                       # muss „GND pad groups: 1“ melden
/usr/bin/python3 make_outputs.py                    # Gerber, BOM/CPL je Variante, Netzliste
```
