# OBD2 sniffer – simple build (ESP32-C5-Zero + MCP2515 module)

Listens through an OBD Y-cable to what another diagnostic tool (OBDeleven) says to the car.
Usage and firmware: `../3_firmware/README.md`, section "Sniffer".

**Status:** firmware builds (`../3_firmware/build-sniff-mcp/`), case checked for collisions, none of it
tried on real hardware. The board dimensions in the case are estimates – **measure before printing**.

| File | Contents |
|---|---|
| `schematic.svg` / `.png` | wiring diagram (generated with `python gen_schematic.py`) |
| `sniffer_plate.3mf` | base and lid side by side, open in Bambu Studio |
| `sniffer_base.stl`, `sniffer_lid.stl` | the same parts as separate files |
| `sniffer_case.scad` | parametric source (OpenSCAD) |
| `preview_open.png`, `preview_plate.png` | views |

## Parts

- Waveshare ESP32-C5-Zero
- MCP2515 module (blue, MCP2515 + TJA1050). Read the crystal: 8 MHz is the default
- OBD2 plug (male) with an open cable, at least 4 wires, Ø ≤ 6.5 mm
- resistors 1 kΩ, 2 kΩ, 10 kΩ, 20 kΩ (one each), heat-shrink tubing
- 2 screws M2.5 × 10 (plastic/self-tapping screw), foam tape, 1 cable tie 2.5 mm
- optional microSD module (3.3 V, without level shifter) – without a card only the phone records

![Wiring](schematic.png)

## Wiring

| From | To |
|---|---|
| OBD pin 6 (CAN-H) | module terminal H |
| OBD pin 14 (CAN-L) | module terminal L |
| OBD pin 4 + 5 | GND (Zero) |
| OBD pin 16 | free, insulate |
| module VCC | Zero 5V |
| module GND | Zero GND |
| module CS | GP6 |
| module SI | GP7 |
| module SCK | GP8 |
| module SO | 1 kΩ → GP9, and GP9 → 2 kΩ → GND |
| module INT | 10 kΩ → RX (GP12), and RX → 20 kΩ → GND |

- **Pull jumper J1 off the module.** The bus in the car is already terminated.
- The dividers are needed because the module runs on 5 V and the ESP's inputs only take 3.3 V.
  In the other direction (SI, SCK, CS) 3.3 V is just below the MCP2515's spec; that almost always
  works, see `../4_breadboard_prototype/README.md`, way B.
- **Solder** the wires instead of Dupont connectors: holds up in a car, and the resistors sit in the wire anyway. The
  case is designed for that (22 mm inner height). With upright Dupont sockets set `h_in = 32`.
- Power through USB-C on the Zero (car USB, power bank, laptop).

## Printing the case (Bambu Lab A1)

Outer size about 101 × 34 × 26 mm. The parts already lie correctly on the plate: base open side up,
lid top side down on the bed (the engraved text prints cleanly on the bed).

- **PETG**, 0.4 mm nozzle, 0.2 mm layers, 3 walls, 15 % infill, no supports.
  PLA is fine for the bench test but gets soft in a car in summer.
- Measure first and enter at the top of `sniffer_case.scad`: `m_l`, `m_w` (module), `z_l`, `z_w`
  (Zero), `cable_d` (OBD cable). Check whether the four hold-downs in the lid hit parts on the module
  (`m_hole`: distance to the mounting holes). Then export again:

```
openscad -D 'part="plate"' -o sniffer_plate.3mf sniffer_case.scad
openscad -D 'part="base"'  -o sniffer_base.stl sniffer_case.scad
openscad -D 'part="lid"'   -o sniffer_lid.stl  sniffer_case.scad
```

## Assembly

1. Cable through the hole in the end wall, tighten it with a cable tie on the rib behind it.
2. Module with foam tape into the left pocket (screw terminal towards the cable), Zero into the right one
   (USB-C towards the opening, push it against the stop).
3. Put the lid on, two screws. The light hole in the lid sits above the RGB LED:
   green = traffic on the bus, blue = quiet with card, red = quiet without card.

## Flashing

```
cd ../3_firmware
idf.py -B build-sniff-mcp -p <port> flash
```

Rebuild (after changes):
`idf.py -B build-sniff-mcp -D SDKCONFIG=build-sniff-mcp/sdkconfig -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.mcp2515;sdkconfig.sniff" build`

In the car: Y-cable into the OBD socket, OBDeleven into one socket, sniffer into the other. Phone onto the WiFi
`OBD2-Sniff` (password `obd2sniff`), `http://192.168.4.1`. Without a card press **"Save recording"**
at the end; the file can be viewed again later via "Open files".
