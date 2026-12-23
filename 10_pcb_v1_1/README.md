# OBD2 Logger C5 – carrier board v1.1

Improved version of `../1_pcb_v1/`: same 40 × 40 mm L shape, same case, same ESP32-C5-Zero pinout (the firmware runs unchanged),
but made for **soldering by hand** with parts from **Reichelt**.

**Status: design, not built and not measured.** KiCad 10 DRC is clean (0 violations, 0 unconnected items), a second, independent
check finds one continuous ground, and the nets and positions of all Zero and OBD pins are identical to v1.0. Circuit and layout were reviewed
twice by a second AI model; the corrections after the second review were checked by script only.

## What changed against v1.0

| | v1.0 | v1.1 |
|---|---|---|
| Parts source | JLCPCB / LCSC | Reichelt, article names in `fab/obd2logger_v1_1_BOM_Reichelt.csv` |
| Smallest part | 0603, TSOT-23-6 | 0805, SO-8, SOT-23 |
| Step-down converter | LMR16006X, 0.6 A | TPS54560, 5 A chip, usable to about 1.5 A because of the 1.9 A inductor: room for the 5 GHz WiFi peaks |
| Output capacitors | 2 × 10 µF | 3 × 22 µF X7R |
| 12 V surge clamp | SMBJ33A (53 V, above the 50 V capacitors) | SMBJ26A (42 V, below them) |
| Diodes | 40 V and 60 V types | one 60 V type for all three |
| Power tracks | 0.4 mm | 0.6 mm plus copper areas around the converter |
| Markings | none for the parts | part names on the board, pin 1 / cathode marks |
| Test pads | none | 12V, 5V, 3V3, GND |
| Card supply capacitor | 10 µF | 4.7 µF: less inrush on the 3.3 V of the Zero |

Costs: the TPS54560 draws 146 µA instead of 28 µA when idle, so parked consumption rises by roughly 0.1 mA.

## Contents

| Path | Purpose |
|---|---|
| `obd2logger_v1_1.kicad_pcb` / `.kicad_pro` | KiCad 10 board, 2 layers, 1.6 mm |
| `fab/obd2logger_v1_1_gerber.zip` | Gerber + drill data for the fab |
| `fab/obd2logger_v1_1_BOM_Reichelt.csv` | parts list with Reichelt article names (semicolon CSV, opens in Excel) |
| `fab/obd2logger_v1_1_netlist.txt` | netlist; there is no `.kicad_sch` |
| `fab/preview_*.png` | both sides, and the empty board: the soldering map with the names that the parts cover later |
| `Loetanleitung_v1_1.pdf` | printable assembly guide (German): 1:1 fit check, shopping list, schematic, soldering steps, tests |
| `gen_pcb.py`, `route_pcb.py`, `check_gnd.py`, `make_outputs.py` | the scripts that generate the board and `fab/` |
| `make_guide.py`, `schematic_v1_1.py` | generate the guide: `python make_guide.py` (needs `reportlab`, `pillow`; reuses `../1_pcb_v1/schematic.py`) |

## Circuit

```
OBD 16 (+12 V) ─ F1 PTC 0.5 A ─┬─ D1 ─ VIN ─ U1 TPS54560 ─ L1 22 µH ─ +5V (5.16 V) ─ D3 ─ Zero "5V"
                               ├─ D5 SMBJ26A → GND                         └─ U2 VCC
                               └─ R4 470k / R5 56k ─ GP1 (ADC, factor 9.39)
OBD 6 / 14 (CAN-H / CAN-L) ─ D4 PESD1CAN ─ U2 TJA1042T/3 ─ TXD GP5, RXD GP4, STB GP0   (VIO = 3V3 from the Zero)
microSD (SPI) ─ CLK GP8, MOSI GP7, MISO GP9, CS GP10; supply through Q1 IRLML6402, gate on GP3 (low = on)
OBD 4 / 5 ─ GND
```

- Output 0.8 V × (1 + R2 180k / R3 33k) = 5.16 V, 538 kHz (R8). Loop R9 / C13 / C14: calculated crossover 10–25 kHz with more than
  80° phase margin for 28–66 µF of effective output capacitance (simple model, not measured).
- CAN termination, SD soft start and the free pins are as in v1.0, see its README.

## Not available at Reichelt

- **Waveshare ESP32-C5-Zero**
- **OBD2 plug J1962 male with solder tails**

All parts in the list were in stock on 2026-12-22/23, L1 and the 1 MΩ resistor in limited numbers; check the basket before ordering. Any 0805 resistor (1 %) or capacitor with the listed value,
voltage and dielectric will do as a replacement.

## Soldering order

Part positions: `fab/preview_F_empty_board.png`. C12 is the only part without a printed name (no room): the pad pair to the right of C11,
above R11.

1. **U1 first.** Tack the pins, then turn the board over and solder the metal pad under the chip through the 1.7 mm hole on the Zero
   side: hot tip, flux, let the solder flow in. The pad is ground and heat sink, the converter does not work reliably without it.
   Cut it flush: the Zero sits on top.
2. U2, D4, Q1, then the 0805/1206 parts, except those around L1 (step 3). Three resistors have the value 47k and two 180k; do not mix up R3 (33k) and R2 (180k).
3. **L1 before its neighbours** C3, C4, C5, C14 and D3: its contacts are underneath, an iron only reaches the pad ends that stick out at the
   corners. Tin the pads thinly, flux, heat the pad ends until the part settles; hot air is easier.
   Then D1, D2, D3, D5: the stripe goes to the side with the printed bar.
4. F1 and J2 last. The eight contact tails of J2 lie open at the front of the socket and can be reached with a fine tip.
   The bare area under the socket is intended: no copper below the contact springs.
5. **Before the Zero goes on:** no short between 12V and GND, then 12 V with a 100 mA limit at OBD 16 / OBD 4.
   Test pad 5V must read 5.0–5.3 V.
6. Kapton tape under the Zero, solder the Zero, then the OBD plug (as in the v1.0 README): cut the 11 unused tails flush, signal tracks run
   where they would lie. The five used tails must not reach beyond their pads (8.5 mm from the board edge); below them there is no foreign copper
   on the same side, because pin 16 carries unfused battery voltage and solder mask is no insulation.

## Check before ordering

1. **Order one microSD socket first and lay it on a 1:1 print** (page 2 of `Loetanleitung_v1_1.pdf`, printed at 100 %). The land pattern of the Molex 503398-1892 was taken from four
   published layouts that agree with each other; Molex's own drawing could not be downloaded. The card enters at the right-hand
   board edge (contact side towards the edge), at the slot of the existing case.
2. **Zero pin rows:** compare the print on your module with `fab/preview_B_zero_side.png`. Not yet checked against a real module.

## Known limits

- **A short on +5V is not switched off safely.** The inductor saturates at 1.9 A and D2 is a 2 A type, but U1 only limits at about 7 A, and
  F1 may not trip because the input current stays low. Do the first test with the 100 mA limit from step 5.
- F1 is specified at room temperature; at 70 °C it holds only about 0.33 A.
- D5 stands off 26 V: a 24 V jump start is fine, 28 V permanently is not. For 12 V vehicles only.
- Powered from USB only, U2 gets no 5 V, but the firmware still reports a CAN driver (same as v1.0).

## Regenerating

Needs KiCad 10 and numpy, scipy, pillow in a folder that KiCad's Python can read:

```
set KPY="C:\Program Files\KiCad\10.0\bin\python.exe"
%KPY% -m pip install --target C:\kpy numpy scipy pillow
set PCB_PYLIB=C:\kpy
%KPY% route_pcb.py 1 8        # placement + routing (order 8) + ground planes, about 1 min; other orders may not finish
%KPY% check_gnd.py            # independent ground check
%KPY% make_outputs.py         # DRC, netlist check, Gerber, parts list, previews; stops if the DRC is not clean
```
