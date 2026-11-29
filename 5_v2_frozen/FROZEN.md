# Frozen on 2026-11-11

v2 (optional GNSS and LTE/eSIM) is on hold until the base board runs in the car.

Done: placement, routing (4 layers), DRC without electrical errors, Gerber, BOM/CPL for four variants,
case, README with pinout and risk list.

Open, in this order:
1. Check the Zero pin positions on a real module (applies to v1 too).
2. Bring in what the base test teaches (CAN timing, sleep thresholds, quiescent current).
3. Firmware: new pinout (`PERI_EN`), modem (AT, upload over LTE), GNSS (NMEA → position in `trips`).
4. Double-check L76K pins 5/18 and the LCSC numbers of the new small parts, source the SARA-R510S.
5. Only then order (variant `lte` or `full`; GNSS can be added by hand later).

Resuming: everything can be regenerated from the scripts:
`route_pcb.py obd2logger_v2 1 0` → `check_gnd.py` → `make_outputs.py` (KiCad 7, `/usr/bin/python3`).
Placement is in `gen_pcb.py`, the router's net order in `route_pcb.py` (`FIRST`).
