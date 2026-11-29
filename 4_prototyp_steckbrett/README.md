# OBD2-Logger C5 – Steckbrett-Prototyp (Konzept- und Firmware-Test)

Ziel: mit fertigen Modulen für zusammen etwa 15–25 € prüfen, ob Abfrage, Speichern und Upload
funktionieren, bevor Geld in eine bestückte Platine fließt. Drei Wege, vom einfachsten zum aufwendigsten.

## Weg A – CAN-Transceiver-Board (empfohlen, Firmware unverändert)

Der ESP32-C5 hat den CAN-Controller schon eingebaut; es fehlt nur der Transceiver.
Ein **SN65HVD230-Board** (3,3 V, ca. 2–4 €) testet deshalb exakt den Code, der später auf der Platine läuft.

| ESP32-C5-Zero | Modul |
|---|---|
| 3V3 | SN65HVD230 3V3, microSD VCC |
| GND | alle GND, OBD Pin 4 + 5 |
| GP5 | SN65HVD230 **CTX** (D) |
| GP4 | SN65HVD230 **CRX** (R) |
| GP7 | microSD MOSI (DI) |
| GP8 | microSD SCK |
| GP9 | microSD MISO (DO) |
| GP10 | microSD CS |
| GP1 | Mitte des Spannungsteilers: OBD Pin 16 — 470 k — **GP1** — 56 k — GND (+ 100 nF nach GND) |
| 5V | 5-V-Ausgang des Step-down-Moduls (siehe „Versorgung“) |

OBD: Pin 6 → CANH, Pin 14 → CANL.

**Wichtig:** Auf den meisten SN65HVD230-Boards sitzt ein 120-Ω-Abschlusswiderstand (meist „R2“ / „121“).
Der muss **runter** – der Fahrzeugbus ist bereits abgeschlossen.

## Weg B – MCP2515-Modul (wenn es schon in der Schublade liegt)

Das blaue Standardmodul (MCP2515 + TJA1050, Quarz 8 MHz) hängt mit am SPI-Bus der Karte.
Die Firmware hat dafür einen zweiten CAN-Treiber (`main/can_mcp2515.c`), der beim Bauen gewählt wird:

```
idf.py -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.mcp2515" set-target esp32c5 build
```

(Quarz 16 MHz: in `sdkconfig.mcp2515` die Zeile `CONFIG_LOGGER_MCP2515_OSC_MHZ=16` setzen.
Nach einem Wechsel des Treibers `sdkconfig` löschen oder `idf.py fullclean`.)

Das Modul braucht **5 V** (wegen des TJA1050), der ESP verträgt an seinen Eingängen aber nur 3,3 V.
Deshalb zwei Spannungsteiler an den beiden Ausgängen des Moduls:

| ESP32-C5-Zero | MCP2515-Modul |
|---|---|
| 5V | VCC |
| GND | GND |
| GP7 | SI (zusammen mit microSD MOSI) |
| GP8 | SCK (zusammen mit microSD SCK) |
| GP9 | **SO über Teiler**: SO — 1 k — GP9 — 2 k — GND (microSD MISO direkt an GP9) |
| GP6 | CS |
| RX (GP12) | **INT über Teiler**: INT — 10 k — RX — 20 k — GND |

microSD, Spannungsteiler an GP1 und OBD-Anschluss wie bei Weg A; GP4/GP5 bleiben frei.
Den Jumper **J1 (120 Ω) am Modul offen lassen**.

Zwei ehrliche Einschränkungen:
- Der MCP2515 verlangt bei 5 V laut Datenblatt 3,5 V als High-Pegel an SI/SCK/CS; 3,3 V liegen knapp darunter.
  Das funktioniert in der Praxis in sehr vielen Aufbauten, ist aber außerhalb der Spezifikation.
  Sauber wäre ein 4-Kanal-Pegelwandler-Modul für SI, SCK, CS (und dann auch SO, INT statt der Teiler).
- Getestet wird damit der MCP2515-Treiber, **nicht** der TWAI-Treiber der späteren Platine.
  Alles oberhalb (ISO-TP, UDS, Dekodierung, Fahrten/Laden, Speicher, Upload) ist identisch.

## Weg C – v1-Leerplatine selbst bestücken

Die Gerberdaten der v1 (`obd2logger_gerber_v1.0a.zip`) lassen sich ohne Bestückung bestellen
(5 Stück, 2 Lagen: wenige Euro plus Versand). Die 30 Bauteile sind von Hand lötbar, wenn du 0603 gewohnt bist:
kleinste Teile sind 0603, der Regler ist ein TSOT-23-6 (0,95 mm Raster), der microSD-Halter hat 1,1 mm Raster.
Die Teile laut `fab/obd2logger_BOM_JLCPCB.csv` kosten bei LCSC/Mouser zusammen grob 10–15 €.

Schrittweise Inbetriebnahme geht auch auf der Platine:
1. Nur Zero, U2, C7, C8, R4, R5, C9 bestücken und **D3 mit einer Drahtbrücke ersetzen** → CAN-Test mit USB-Versorgung.
2. microSD-Teil: J2, Q1, R6, R7, C10, C11, C12, R11, R12.
3. Zuletzt die 12-V-Seite: F1, D5, D1, C1, C2, U1, C4, D2, L1, C5, C6, R2, R3 – dann die Brücke an D3 wieder
   durch die Diode ersetzen und vor dem Aufstecken des Zero die 5 V nachmessen.

## Versorgung (Weg A und B)

- **Erste Tests:** Zero über USB am Laptop, nur CANH, CANL, GND und der Spannungsteiler gehen ans Auto.
  So siehst du gleichzeitig das Log (`idf.py monitor`).
- **Autark:** Step-down-Modul 12 V → 5 V (MP1584, Mini360 o. ä.) von OBD Pin 16 an den 5V-Pin des Zero.
  Vorher ohne Last auf 5,0 V einstellen. **Sicherung 1 A** direkt am Pin 16 – der Pin ist Dauerplus.
  USB und Step-down nicht gleichzeitig anschließen (oder eine Schottky-Diode in die 5-V-Leitung, wie D3 auf der Platine).
- Die microSD-Platine muss eine **3,3-V-Ausführung ohne Pegelwandler** sein. Die verbreiteten 5-V-Module mit
  74LVC125 geben MISO nicht frei und blockieren bei Weg B den MCP2515.
- Ohne Spannungsteiler an GP1 misst der Logger 0 V und läuft am USB: Er schläft nie, fragt aber den Bus ab, sobald
  der Transceiver Strom hat und ein Auto antwortet. microSD ist dafür nicht nötig (siehe `3_firmware/README.md`,
  „Minimalaufbau“). Nicht im Auto stecken lassen, er hält sonst den Bus wach.

## Reihenfolge beim Testen

1. Am Tisch: flashen, Karte mit `CONFIG.TXT`, Log ansehen – Karte gefunden, WLAN verbunden, Zeit bezogen.
   Bei Weg B darf nicht „no MCP2515 answering“ erscheinen.
2. Im Auto mit Zündung an: Im Log müssen Antworten der Steuergeräte kommen, die LED blinkt grün je Abfragerunde.
3. Nach ein paar Minuten in InfluxDB nachsehen: Tabelle `signals`, nach einer Fahrt `trips`.
4. Erst danach: Verhalten beim Abschließen (schläft der Logger ein, schläft das Auto ein?) – Ruhestrom messen.

Stand: Die Firmware ist auf dem PC geprüft (Dekodierung gegen jolt: 1854 Prüfungen ohne Fehler; beide
CAN-Treiber gegen nachgebildete Header übersetzt), aber noch **nie mit ESP-IDF gebaut und nie am Auto gelaufen**.
Rechne beim ersten `idf.py build` mit einzelnen Fehlermeldungen – schick sie mir, dann korrigiere ich.
