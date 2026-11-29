# OBD2 Logger C5 – breadboard prototype (concept and firmware test)

Goal: use off-the-shelf modules for about €15–25 in total to check that polling, storing and uploading
work before money goes into an assembled board. Three ways, from the simplest to the most involved.

## Way A – CAN transceiver board (recommended, firmware unchanged)

The ESP32-C5 already has the CAN controller built in; only the transceiver is missing.
A **SN65HVD230 board** (3.3 V, about €2–4) therefore tests exactly the code that will later run on the board.

| ESP32-C5-Zero | Module |
|---|---|
| 3V3 | SN65HVD230 3V3, microSD VCC |
| GND | all GND, OBD pin 4 + 5 |
| GP5 | SN65HVD230 **CTX** (D) |
| GP4 | SN65HVD230 **CRX** (R) |
| GP7 | microSD MOSI (DI) |
| GP8 | microSD SCK |
| GP9 | microSD MISO (DO) |
| GP10 | microSD CS |
| GP1 | middle of the voltage divider: OBD pin 16 — 470 k — **GP1** — 56 k — GND (+ 100 nF to GND) |
| 5V | 5 V output of the step-down module (see "Power") |

OBD: pin 6 → CANH, pin 14 → CANL.

**Important:** most SN65HVD230 boards carry a 120 Ω termination resistor (usually "R2" / "121").
It has to **come off** – the vehicle bus is already terminated.

## Way B – MCP2515 module (if one is already in the drawer)

The common blue module (MCP2515 + TJA1050, 8 MHz crystal) shares the card's SPI bus.
The firmware has a second CAN driver for it (`main/can_mcp2515.c`), selected at build time:

```
idf.py -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.mcp2515" set-target esp32c5 build
```

(16 MHz crystal: set `CONFIG_LOGGER_MCP2515_OSC_MHZ=16` in `sdkconfig.mcp2515`.
After switching the driver delete `sdkconfig` or run `idf.py fullclean`.)

The module needs **5 V** (because of the TJA1050), but the ESP's inputs only take 3.3 V.
Hence two voltage dividers on the module's two outputs:

| ESP32-C5-Zero | MCP2515 module |
|---|---|
| 5V | VCC |
| GND | GND |
| GP7 | SI (shared with microSD MOSI) |
| GP8 | SCK (shared with microSD SCK) |
| GP9 | **SO through a divider**: SO — 1 k — GP9 — 2 k — GND (microSD MISO directly on GP9) |
| GP6 | CS |
| RX (GP12) | **INT through a divider**: INT — 10 k — RX — 20 k — GND |

microSD, the divider on GP1 and the OBD connection as in way A; GP4/GP5 stay free.
Leave **jumper J1 (120 Ω) on the module open**.

Two honest limitations:
- At 5 V the MCP2515 datasheet asks for 3.5 V as the high level on SI/SCK/CS; 3.3 V is just below that.
  It works in practice in a great many builds, but it is outside the spec.
  The clean way is a 4-channel level shifter module for SI, SCK, CS (and then also SO, INT instead of the dividers).
- This tests the MCP2515 driver, **not** the TWAI driver of the final board.
  Everything above it (ISO-TP, UDS, decoding, trips/charging, storage, upload) is identical.

## Way C – assemble a bare v1 board yourself

The v1 Gerber data (`obd2logger_gerber_v1.0a.zip`) can be ordered without assembly
(5 pieces, 2 layers: a few euros plus shipping). The 30 parts can be hand-soldered if you are used to 0603:
the smallest parts are 0603, the regulator is a TSOT-23-6 (0.95 mm pitch), the microSD holder has a 1.1 mm pitch.
The parts in `fab/obd2logger_BOM_JLCPCB.csv` cost roughly €10–15 together at LCSC/Mouser.

Step-by-step bring-up works on the board too:
1. Fit only the Zero, U2, C7, C8, R4, R5, C9 and **replace D3 with a wire bridge** → CAN test powered from USB.
2. microSD part: J2, Q1, R6, R7, C10, C11, C12, R11, R12.
3. Finally the 12 V side: F1, D5, D1, C1, C2, U1, C4, D2, L1, C5, C6, R2, R3 – then replace the bridge at D3 with
   the diode again and measure the 5 V before plugging the Zero on.

## Power (ways A and B)

- **First tests:** Zero on USB from a laptop, only CANH, CANL, GND and the voltage divider go to the car.
  That way you see the log at the same time (`idf.py monitor`).
- **Standalone:** step-down module 12 V → 5 V (MP1584, Mini360 or similar) from OBD pin 16 to the Zero's 5V pin.
  Set it to 5.0 V without load first. **1 A fuse** right at pin 16 – that pin is permanent plus.
  Do not connect USB and the step-down at the same time (or put a Schottky diode in the 5 V line, like D3 on the board).
- The microSD board must be a **3.3 V version without level shifter**. The common 5 V modules with a
  74LVC125 do not release MISO and block the MCP2515 in way B.
- Without the divider on GP1 the logger measures 0 V and runs on USB: it never sleeps, but polls the bus as soon as
  the transceiver has power and a car answers. No microSD is needed for that (see `3_firmware/README.md`,
  "Minimal set-up"). Do not leave it plugged into the car, it keeps the bus awake.

## Test order

1. On the bench: flash, card with `CONFIG.TXT`, look at the log – card found, WiFi connected, time set.
   With way B "no MCP2515 answering" must not appear.
2. In the car with ignition on: the log must show replies from the ECUs, the LED blinks green per polling round.
3. After a few minutes look in InfluxDB: table `signals`, after a drive `trips`.
4. Only then: behaviour when locking the car (does the logger fall asleep, does the car fall asleep?) – measure the quiescent current.

Status: the firmware builds with ESP-IDF 5.5.6 and passes the host tests (decoding against jolt: 1854 checks without
errors). It runs on a mock-up (Zero + SN65HVD230, no card, no divider) including Bluetooth and update over Bluetooth,
but **has not run on a car yet**.
