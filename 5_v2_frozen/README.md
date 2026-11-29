# OBD2 Logger C5 – version 2 (GNSS and LTE/eSIM optional)

One board, four assembly variants. GNSS and cellular are independent of each other;
the base is electrically the same as v1 (apart from the pin change listed below).

| Variant | Files in `fab/` | additionally fitted |
|---|---|---|
| base | `*_BOM_base.csv`, `*_CPL_base.csv` | – (30 parts) |
| gps  | `*_gps.csv`  | + L76K, U.FL, 5 small parts (37) |
| lte  | `*_lte.csv`  | + SARA-R510S, 2nd buck converter, eSIM footprint, U.FL, level shifter (52) |
| full | `*_full.csv` | both (59) |

The Gerber data (`obd2logger_v2_gerber.zip`) is the same for all variants.

## Dimensions

| | v1 | v2 |
|---|---|---|
| Board | 40 × 40 mm, 2 layers | 40 × 45.5 mm, 4 layers |
| Case outside | 45 × 56 × 22 mm | 45 × 61.5 × 22 mm |

Width and thickness are unchanged, the length grows by 5.5 mm. That only works because
both sides are populated and the modem sits under the ESP32-C5-Zero.

## Layout

- **F.Cu** (KiCad front = underside of the dongle, OBD pins 9–16): protection, CAN,
  microSD, LTE modem (under the Zero), eSIM chip, bulk capacitors, U.FL for LTE.
- **In1.Cu**: continuous ground plane.
- **In2.Cu**: power and long signal runs.
- **B.Cu** (top side, OBD pins 1–8): ESP32-C5-Zero, both buck converters, GNSS module with U.FL,
  level shifter.

In v2 the Zero is **soldered flat by its castellations** (SMD pads, no holes);
headers are no longer possible – the space underneath belongs to the modem.
If the underside of your Zero has exposed test pads: put a piece of Kapton tape underneath.

## ESP32-C5-Zero pinout

| Pin | v1 | v2 |
|---|---|---|
| GP0 | CAN_STB | **MDM_PWRKEY** (high = the modem's PWR_ON is pulled to ground) |
| GP1 | VBAT_SENSE | VBAT_SENSE |
| GP2 | – | **MDM_EN** (high = modem converter on; 100 k to ground) |
| GP3 | SD_EN | **PERI_EN** (low = microSD + GNSS powered **and** CAN active) |
| GP4 / GP5 | CAN_RX / CAN_TX | unchanged |
| GP6 | – | **GNSS_TX** (NMEA from the L76K, 9600 Bd, receive only) |
| GP7–GP10 | SD MOSI / CLK / MISO / CS | unchanged |
| TX (GP11) | – | **UART to the modem** (ESP transmits) |
| RX (GP12) | – | **UART from the modem** |

Consequence for the firmware: `CAN_STB` and `SD_EN` are merged into one signal (both were
active at the same time anyway). The console has to be on USB-Serial-JTAG because UART0 now
goes to the modem. GP2 and GP7 are strapping pins of the C5; both sit at a harmless level at
boot, but check that on the first sample anyway.

## GNSS option

- Quectel **L76KB-A58** (LCSC C2916234), 10.1 × 9.7 mm, powered from the switched
  3.3 V rail `VPERI`, `V_BCKP` permanently on 3.3 V (warm start after wake-up).
- Antenna **external via U.FL** (J4). L3/R16 feed an active antenna from `VDD_RF`;
  leave both out for a passive antenna.
- Only the module's transmit line is wired (no free pin for commands to the module).
- The module has edge pads and can be **retrofitted by hand**.

## LTE / eSIM option

- u-blox **SARA-R510S-01B** (LTE-M / NB-IoT, 16 × 26 × 2.2 mm), UART at 1.8 V.
  Level shifter with three BSS138; with the modem off the lines are disconnected.
  RTS and DTR are tied to ground (no flow control: `AT&K0`).
- Its own buck converter (U3, LMR16006) at **3.7 V**, switched by `MDM_EN` and off
  during sleep. 2 × 100 µF right at the modem for the transmit peaks (max. 395 mA per datasheet).
- **SIM: MFF2 solder chip only (U6)**, pinout per ETSI TS 102 671 (1 GND, 3 I/O, 6 CLK, 7 RST,
  8 VCC). A holder for a plug-in SIM does not fit at this size.
- Antenna via U.FL (J3), 0.35 mm trace ≈ 50 Ω on the JLC04161H-7628 stack-up.
- Power-up: `MDM_EN` high → wait 100 ms → `MDM_PWRKEY` high for 1–2 s → after a few
  seconds the modem answers `AT` (115200 Bd).
- The LGA module can **not** be soldered by hand – the fab has to fit this option.

## Ordering at JLCPCB

- 4 layers, 1.6 mm, stack-up **JLC04161H-7628** (for the 50 Ω traces), tented vias.
- **Double-sided assembly** (standard PCBA). The CPL files contain `Top`/`Bottom`;
  check the rotation of the bottom side in the JLCPCB preview.
- Not from JLCPCB stock: SARA-R510S (LCSC C5276608 was not available at the time of research
  → "Global Sourcing" or consign it), the eSIM chip (always consign it or have it soldered on
  later), possibly the U.FL sockets.
- By hand: ESP32-C5-Zero, OBD plug, optionally the GNSS module.

## Case

`enclosure/obd2logger_v2_case.scad` – like v1, 5.5 mm longer, slot in the back wall for the
GNSS antenna cable (`gnss_slot`). The LTE antenna (self-adhesive flex antenna with a
U.FL cable) fits in the free space next to the Zero or on the back wall.
The plug dimensions are still estimates and have to be measured.

## Verification status

Checked: design rule check without electrical errors and without unconnected items,
ground connected (`check_gnd.py`), SARA-R5 and MFF2 pinouts against the datasheets.

Not checked / risks:

1. None of it has been built. The firmware knows neither the modem nor GNSS nor the new pinout.
2. As in v1, the Zero pin positions come from the schematic and the family convention – compare
   them with the print on the module before ordering.
3. L76K: pins 5 and 18 (WAKE_UP/SET, named differently depending on the datasheet revision) are left
   open; double-check in the current hardware design document.
4. LCSC numbers of the new small parts (0402 resistors, 100 µF, BSS138, 47 nH) are not
   filled in or not verified – JLCPCB suggests parts during the BOM match.
5. RF: an LTE antenna in a 45 mm case in the footwell is a compromise at 800 MHz;
   no matching network provided. GNSS reception in the footwell only with a remote antenna.
6. The converters sit 10–15 mm from the GNSS module; interference is possible.
7. A BSS138 at 1.8 V gate voltage works close to its threshold – common, but measure it
   at 115200 Bd on the sample.

## Regenerating

```
/usr/bin/python3 route_pcb.py obd2logger_v2 1 0     # placement + routing + DRC (order 0)
/usr/bin/python3 check_gnd.py                       # must report "GND pad groups: 1"
/usr/bin/python3 make_outputs.py                    # Gerber, BOM/CPL per variant, netlist
```
