# OBD2 Logger C5

| Folder | Contents | Status |
|---|---|---|
| `1_pcb_v1/` | Base board 40 × 40 mm: KiCad, Gerber v1.0a, BOM, CPL, netlist | ready to order (assembled or bare) |
| `2_case_3d_print/` | Case for v1: 3MF print plate, STL, OpenSCAD source, `PRINTING.md` | measure the connector first |
| `3_firmware/` | ESP-IDF project, CAN via TWAI or MCP2515, Bluetooth for the app, car GPS, update over Bluetooth | builds with ESP-IDF 5.5.6, host tests pass, runs on a mock-up (Zero + transceiver), not yet tested on a car |
| `4_breadboard_prototype/` | Wiring for a test with off-the-shelf modules | – |
| `5_v2_frozen/` | v2 with optional GNSS and LTE/eSIM | on hold, see `FROZEN.md` |
| `6_sniffer/` | Sniffer that listens to another diagnostic tool: Zero + MCP2515 module, wiring diagram, case | firmware builds, not tested |
| `7_ios_app/` | iOS app (SwiftUI): live values, trips, settings, firmware update; protocol in `PROTOCOL.md` | built and tested by GitHub Actions, TestFlight via `TESTFLIGHT.md` |

Nothing has run on a car yet. The open risks are listed in the README of each folder.
