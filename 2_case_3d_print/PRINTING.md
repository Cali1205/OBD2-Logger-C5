# Printing the case (v1 base board, 40 × 40 mm)

| File | Contents |
|---|---|
| `obd2logger_case_plate.3mf` | both half shells side by side, already oriented – open in Bambu Studio |
| `case_lower.stl`, `case_upper.stl` | the same parts as separate files |
| `obd2logger_case.scad` | parametric source (OpenSCAD) |

The parts already lie open side up on the bed; do not rotate them.
Outer size when assembled about 45 × 56 × 22 mm.

## Settings (suggestion)

- Material **PETG** (or ASA/ABS). PLA gets soft in a car in summer.
- 0.4 mm nozzle, 0.2 mm layer height, 3 walls, 15–20 % infill.
- Supports: probably not needed (only short bridges over the USB and card openings) – check the slicer preview.
- Assembly: 2 screws M2.5 × 10 (plastic/self-tapping screw), optionally a 2.5 mm cable tie in the groove at the connector.

## Before printing: measure the connector

The OBD connector dimensions are **estimates**. Measure your connector, enter the values at the top of the
`.scad` file (`rb_w`, `rb_h`, `rb_len`, `mp_w`, `mp_h`) and export again:

```
openscad -D 'part="lower"' -o case_lower.stl obd2logger_case.scad
openscad -D 'part="upper"' -o case_upper.stl obd2logger_case.scad
openscad -D 'part="plate"' -o obd2logger_case_plate.3mf obd2logger_case.scad
```

The case fits the **v1 board**. The breadboard prototype does not fit inside; the v2 case is in
`5_v2_frozen/enclosure/`.
