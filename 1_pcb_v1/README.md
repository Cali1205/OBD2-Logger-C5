# OBD2 Logger C5 – carrier board for the Waveshare ESP32-C5-Zero (v1.0)

CAN data logger as a plug-in OBD2 dongle: reads the vehicle CAN through the OBD socket, buffers on microSD and
transfers over WiFi (2.4/5 GHz) or BLE as soon as home WiFi or a phone is in range.

**Status: design, not built and not measured.** KiCad DRC is clean (0 clearance errors, 0 unconnected items),
a second, independent check confirms a continuous ground plane. Before ordering, work through
"Check before ordering" below.

## Contents

| Path | Purpose |
|---|---|
| `obd2logger.kicad_pcb` / `.kicad_pro` | KiCad 7 board (2 layers, 40 × 40 mm, L shape) |
| `fab/obd2logger_gerber_v1.0a.zip` | Gerber + drill data for the fab |
| `fab/obd2logger_BOM_JLCPCB.csv`, `fab/obd2logger_CPL_JLCPCB.csv` | bill of materials and placement data (JLCPCB format, top side only) |
| `fab/obd2logger_netlist.txt` | netlist (replaces the schematic, see below) |
| `fab/preview_*.png` | views of both sides |
| `Loetanleitung_v1.pdf` | printable assembly guide (German) with schematic, position maps and tests |
| `gen_pcb.py`, `route_pcb.py`, `check_gnd.py`, `make_outputs.py` | the scripts that generated the board and `fab/` |
| `make_guide.py`, `schematic.py` | generate the guide: `python make_guide.py .` (needs `reportlab`, `pillow`) |

The case is in `../2_case_3d_print/`, the firmware in `../3_firmware/`. `../10_pcb_v1_1/` is the improved, hand-solderable version of this board.

There is **no KiCad schematic** (`.kicad_sch`). The circuit is defined as a netlist in `gen_pcb.py`, and the board
was generated directly from it. A custom grid router (`route_pcb.py`) did the routing, not KiCad.

## Circuit

```
OBD 16 (+12 V) ─ F1 PTC 0.5 A ─┬─ D1 Schottky ─ VIN ─ U1 LMR16006X ─ L1 22 µH ─ +5V (5.16 V) ─ D3 ─ Zero "5V"
                               ├─ D5 TVS SMBJ33A → GND                              └─ U2 VCC
                               └─ R4 470k / R5 56k ─ GP1 (ADC, factor 9.39)
OBD 6 / 14 (CAN-H / CAN-L) ─ D4 ESD ─ U2 TJA1042T/3 ─ TXD GP5, RXD GP4, STB GP0   (VIO = 3V3 from the Zero)
microSD (SPI) ─ CLK GP8, MOSI GP7, MISO GP9, CS GP10; supply through Q1 (P-FET), gate on GP3 (low = on)
OBD 4 / 5 ─ GND
```

- **Buck U1 (LMR16006X, 60 V, 0.6 A, Iq 28 µA):** R2 270k / R3 47k → 0.765 V × (1 + 270/47) = 5.16 V.
  After D3 about 4.7–4.8 V reach the Zero's 5V pin; its own regulator makes 3.3 V from that.
  D3 keeps USB and the car supply from feeding each other – USB may be plugged in while in the car.
- **CAN:** TJA1042T/3 with a 5 V bus side and 3.3 V logic. STB has an internal pull-up: when the ESP32 sleeps, the
  transceiver goes to standby and pulls RXD low on bus activity. GP4 is an LP GPIO, so it can wake from deep sleep.
  **No termination resistor** – a diagnostic device must not terminate the bus.
- **microSD:** switchable supply (R6 1M, R7 47k, C10 100n = soft start ~5 ms). Pull-ups only on DAT1/DAT2;
  enable the ESP32's internal pull-ups for MISO/CS/MOSI. Drive the SPI pins low/high-Z before switching the card off.
- **Free:** GP2, GP6, RX, TX (all reachable as pads on the Zero). GP13/14 = USB.

### ESP32-C5-Zero pinout

| GPIO | Function | | GPIO | Function |
|---|---|---|---|---|
| GP0 | CAN_STB (high = standby) | | GP7 | SD_MOSI |
| GP1 | VBAT_SENSE (ADC1_CH0) | | GP8 | SD_CLK |
| GP3 | SD_EN (low = card on) | | GP9 | SD_MISO |
| GP4 | CAN_RX | | GP10 | SD_CS |
| GP5 | CAN_TX | | GP27 | RGB LED (on the Zero) |

## Bill of materials

SMD parts (assembled by the fab): see `fab/obd2logger_BOM_JLCPCB.csv` – 30 parts, 24 line items.

Source these yourself:

| Qty | Part | Note |
|---|---|---|
| 1 | Waveshare ESP32-C5-Zero | solder the version without headers (castellated) flat; with headers works too |
| 1 | OBD2 plug J1962 type A, male, 16 pins, **straight solder tails** | 4.0 mm pitch, 8.6 mm row spacing |
| 1 | microSD card | "Industrial"/"High Endurance", because of the temperature in a car |
| – | Kapton tape | between the Zero and the carrier board |

## Assembly

1. Order the board with SMD assembly (2 layers, 1.6 mm, assemble the top side).
2. Put Kapton tape on the Zero side (the area under the module, keep the pads free). There are vias under the
   Zero and the module has test points underneath – solder mask alone is not enough insulation.
3. Solder the Zero: USB socket towards the board edge, antenna over the cut-out.
4. Kapton tape on the strip between the board edge and the pads of pins 16, 14 (component side) and 6 (Zero side): ground copper lies
   under these tails, separated only by solder mask, and pin 16 is unfused battery voltage. On the OBD plug bend the five tails needed (4, 5, 6, 14, 16) about 20° inwards, cut the others flush.
   Slide the board between the two rows (edge about 1.5 mm behind the plug body):
   pins 4/5/6 onto the pads on the Zero side, 14/16 onto the component side. Solder.
5. Check continuity: OBD 16 → F1, OBD 4/5 → GND, no short 16 ↔ 4. Test on a bench supply first (12 V,
   current limit 100 mA): +5V rail ≈ 5.2 V.
6. Case: put the plug into the lower shell (secure with 2K glue if it has little shoulder), press the upper shell on
   until all hooks click (no screws, see `../2_case_3d_print/PRINTING.md`).

Case size about 46 × 58 × 23 mm. Print: both shells open side up,
no supports; PETG or ASA (PLA gets soft in a car in summer). Light/translucent material lets the RGB LED shine through.

## Check before ordering

1. **Zero pin rows.** The mapping comes from the Waveshare schematic (header H1, pin 1 = 5V … 18 = TXD)
   and the layout common to the Zero family (USB at the top: left 5V, GND, 3V3, GP0…GP5; right TX, RX, USB, GP10…GP6).
   I could not read the pinout image itself. Compare the print on your board with
   `fab/preview_B_zero_side.png` – a swapped row would put 5 V on a GPIO.
2. **OBD plug.** The board only assumes the standard pitch. The case, however, depends on the shape of your
   plug: measure and adjust `rb_w`, `rb_h`, `rb_len`, `mp_w`, `mp_h` in the `.scad`. The defaults are estimates.
3. **LCSC numbers.** Checked: C87080 (LMR16006XDDCR), C132227 (TJA1042T/3/1J) and C114218 (DM3AT-SF-PEJM5).
   The numbers for the resistors, capacitors, B5819W and AO3401A are from memory; pick the empty fields
   (PTC, SMBJ33A, SS16, 22 µH inductor, NUP2105L, 270k) in the JLCPCB catalogue. The BOM import shows the
   part it matched – double-check there.
4. **Part orientation.** JLCPCB rotates some packages differently from KiCad. Check the polarity of D1–D5, U1, U2, Q1
   in the placement preview.

## Limits of the design

- Input protection (PTC, 33 V TVS, 60 V regulator) is sensibly sized but not tested to ISO 7637/16750.
- Quiescent current estimated at 0.5–1 mA at 12 V (buck 28 µA, divider 23 µA, transceiver ~10 µA, the rest: Zero with
  RGB LED and regulator). Not measured.
- The microSD socket is only rated down to −25 °C.
- Layout routed by script: electrically correct according to DRC, but not EMC-optimised. Power nets 0.4 mm,
  0.2 mm at a few narrow spots (+5V, max ~0.3 A – not critical).
- CAN only (ISO 15765, all cars from about 2008). No K-line.
- The firmware (`../3_firmware/`) runs in the car on a mock-up, not on this board yet; details in its README.

## Regenerating

```
python3 route_pcb.py obd2logger 1 9     # placement + routing (order 9) + ground planes + DRC
python3 check_gnd.py                    # independent ground check
python3 make_outputs.py                 # Gerber, BOM, CPL, netlist
```
