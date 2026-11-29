# Stand eingefroren am 2026-11-11

Die v2 (GNSS und LTE/eSIM optional) ruht, bis die Basis am Auto läuft.

Fertig: Platzierung, Routing (4 Lagen), DRC ohne elektrische Fehler, Gerber, BOM/CPL für vier Varianten,
Gehäuse, README mit Pinbelegung und Risikoliste.

Offen, in dieser Reihenfolge:
1. Zero-Pinlage am echten Modul prüfen (gilt auch für v1).
2. Erfahrungen aus dem Basistest einarbeiten (CAN-Timing, Schlafschwellen, Ruhestrom).
3. Firmware: neue Pinbelegung (`PERI_EN`), Modem (AT, Upload über LTE), GNSS (NMEA → Position in `trips`).
4. L76K-Pins 5/18 und LCSC-Nummern der neuen Kleinteile gegenprüfen, SARA-R510S beschaffen.
5. Erst dann bestellen (Variante `lte` oder `full`, GNSS ist von Hand nachrüstbar).

Wiederaufnahme: dieses Paket in einem neuen Chat hochladen. Alles ist aus den Skripten neu erzeugbar:
`route_pcb.py obd2logger_v2 1 0` → `check_gnd.py` → `make_outputs.py` (KiCad 7, `/usr/bin/python3`).
Placement steht in `gen_pcb.py`, die Netzreihenfolge des Routers in `route_pcb.py` (`FIRST`).
