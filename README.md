# OBD2 Logger C5

| Folder | Contents | Status |
|---|---|---|
| `1_pcb_v1/` | Base board 40 × 40 mm: KiCad, Gerber v1.0a, BOM, CPL, netlist, assembly guide (German PDF) | parts ordered, not built yet |
| `2_case_3d_print/` | Case for v1: 3MF print plate, STL, OpenSCAD source, `PRINTING.md` | measure the connector first |
| `3_firmware/` | ESP-IDF project, CAN via TWAI or MCP2515, Bluetooth for the app, car GPS, optional Car2X reception, update over Bluetooth | builds with ESP-IDF 5.5.6, host tests pass, records drives in the car on a mock-up (Zero + transceiver, USB powered) |
| `4_breadboard_prototype/` | Wiring for a test with off-the-shelf modules | – |
| `5_v2_frozen/` | v2 with optional GNSS and LTE/eSIM | on hold, see `FROZEN.md` |
| `6_sniffer/` | Sniffer that listens to another diagnostic tool: Zero + MCP2515 module, wiring diagram, case | firmware builds, not tested |
| `7_ios_app/` | iOS app (SwiftUI): live values, trips, Car2X map, CAN sniffer, settings, firmware update; protocol in `PROTOCOL.md` | built and tested by GitHub Actions, TestFlight via `TESTFLIGHT.md` |
| `8_grafana/` | Grafana dashboard for the InfluxDB 3 data (SQL data source): charge, power, temperatures, 12 V, route map, trips, charges. Import `obd2logger.json`, pick the data source for the logger's database; `make_dashboard.py` rebuilds it | in use |
| `9_replay/` | 3D replay of one recorded drive in the browser: map, terrain, car, values; `export_trip.py` fetches the drive from InfluxDB | works with recorded drives |
| `10_pcb_v1_1/` | Improved base board, same size, case and firmware as v1: hand-solderable, parts from Reichelt, stronger 5 V supply. KiCad 10, Gerber, parts list, assembly guide (German PDF) | design, not built |

The boards have not been built yet; so far only the mock-up runs in the car. The open risks are listed in the README of each folder.
