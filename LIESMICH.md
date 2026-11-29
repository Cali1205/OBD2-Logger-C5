# OBD2-Logger C5 – aktueller Stand (16.11.2026)

| Ordner | Inhalt | Stand |
|---|---|---|
| `1_platine_v1/` | Basisplatine 40 × 40 mm: KiCad, Gerber v1.0a, BOM, CPL, Netzliste | bestellbar (bestückt oder leer) |
| `2_gehaeuse_3d-druck/` | Gehäuse zur v1: 3MF-Druckplatte, STL, OpenSCAD-Quelle, `DRUCKEN.md` | Steckermaße nachmessen |
| `3_firmware/` | ESP-IDF-Projekt, CAN wahlweise über TWAI oder MCP2515, Bluetooth für die App, GPS des Autos, Update per Bluetooth | baut mit ESP-IDF 5.5.6, PC-Tests grün, nicht am Auto getestet |
| `4_prototyp_steckbrett/` | Verdrahtung für den Test mit fertigen Modulen | – |
| `5_v2_eingefroren/` | v2 mit optionalem GNSS und LTE/eSIM | ruht, siehe `EINGEFROREN.md` |
| `6_sniffer/` | Sniffer zum Mitlesen eines anderen Diagnosegeräts: Zero + MCP2515-Modul, Verdrahtungsplan, Gehäuse | gebaut (Firmware), nicht getestet |
| `7_ios_app/` | iOS-App (SwiftUI): Live-Werte, Fahrten, Einstellungen, Firmware-Update; Protokoll in `PROTOKOLL.md` | Protokollteil auf dem PC geprüft, Oberfläche nie in Xcode gebaut |

Nichts davon ist bisher gebaut oder am Auto gelaufen. Die offenen Risiken stehen in den README-Dateien
der einzelnen Ordner.
