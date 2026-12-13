# Printing the case (v1 base board, 40 × 40 mm)

| File | Contents |
|---|---|
| `obd2logger_case_plate.3mf` | both half shells side by side, already oriented – open in Bambu Studio |
| `case_lower.stl`, `case_upper.stl` | the same parts as separate files |
| `obd2logger_case.scad` | parametric source (OpenSCAD) |

The parts already lie open side up on the bed; do not rotate them.
Outer size when assembled about 46 × 58 × 23 mm, with 45° bed-friendly edge chamfers, rounded corners,
rear grip grooves, debossed port labels (`USB`, `SD`, `OBD2 · C5`), and an LED lightpipe hole.

## Closing and opening

The shells snap together with no screws or glue:
- **4 tapered cantilever hooks** on the lid catch in full through-windows in the lower shell's lip.
- **2 front collar snap-beads** lock the shells right beside the OBD plug so pulling the dongle out of a tight car socket cannot pry the front open.

- **Close:** place the board and OBD plug into the lower shell, align the lid and press down until the front collar and all 4 hooks click.
- **Open:** insert a coin or flat screwdriver into the pry notch in the rear seam and twist gently. The hooks have a 40° release ramp so they disengage without breaking.

If the snap fit feels too tight or too loose, adjust `hook_d` (default `0.65` mm; `0.55` = looser, `0.75` = tighter) and `bead_d` (default `0.35` mm) in `obd2logger_case.scad`.

## Status LED lightpipe (optional)

The lid has a Ø 1.9 mm hole with an internal 45° light-catcher funnel above the ESP32-C5-Zero RGB LED (`led_x`, `led_y`).
- Leave it open as a clean pinhole, **or** press a ~3 mm piece of clear **1.75 mm PETG/PC filament** in flush as a DIY lightpipe.
- Check the LED position on your ESP32-C5-Zero revision before printing (adjust `led_x`/`led_y` or set `led_hole = false`).

## Settings (suggestion)

- Material **PETG** (or ASA/ABS). PLA softens in a car in summer and is too brittle for repeated snap-hook openings.
- 0.4 mm nozzle, 0.2 mm layer height, **3 walls** (so lip, outer skirt, and hook arms print solid), 15–20 % infill.
- Supports: **none needed** (all bed edges use 45° chamfers, hook windows and text grooves bridge cleanly).
- Optional toggles at the top of `obd2logger_case.scad`: `grip_grooves`, `led_hole`, `labels`, `tie_groove`.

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
