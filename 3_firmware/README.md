# OBD2 Logger C5 – firmware (ESP-IDF)

Reads a VW MEB (ID. Buzz) through the OBD socket, buffers on microSD and uploads to InfluxDB 3
as soon as a known WiFi (home network or phone hotspot) is in range.

Plus an iOS app over Bluetooth: current values, configuration, firmware update (`../7_ios_app/`).

**Status:** all variants build with ESP-IDF v5.5.6 without warnings, the host tests pass. A mock-up (Zero +
transceiver board, USB powered, no card) records real drives in the car, with the iPhone app and uploads over WiFi.
The **carrier board, the microSD path and sleep/wake by the 12 V voltage are not tested yet**. What is checked and what is not
is listed under "Test status".

## Layout

```
components/core/        hardware-independent, tested on the PC
  core.h                the declarations, grouped by file
  isotp.c, decode.c     ISO-TP and UDS checks, answers to numbers
  round.c, session.c    a read round: requests and values; trips, charging sessions, stored line to line protocol
  cfg.c                 configuration (CONFIG.TXT)
  text.c, syncs.c       line protocol fields, dates, time mapping, RAM ring; clock references
  status_json.c, kept.c, jolt.c   what goes to the app and to jolt
  profile_meb.c         GENERATED from jolt/frontend/platforms/meb.js (90 requests, 7 ECUs, with GPS)
  geoid.c               GENERATED EGM96 sea level above the GPS ellipsoid, 2° grid (for the car's altitude)
main/
  app_main.c            flow: sleep – check voltage – poll – let the car rest
  obd_round.c           a read round into a stored line; the car's clock; its fault codes
  trips.c               trip and charge summaries, and the running one kept over a lost supply
  can_bus.c             request/response (ISO-TP flow, timeouts)
  can_twai.c            CAN through the built-in TWAI controller (board or transceiver board)
  can_mcp2515.c         CAN through an MCP2515 module on the SPI bus (breadboard; selected by sdkconfig.mcp2515)
  storage.c             waiting lines: card or no card
  sd_card.c, sdlog.c    microSD power and mount; log files, upload pointer
  cfg_store.c           settings: CONFIG.TXT, or NVS without a card
  flashbuf.c            without a card: lines in the flash buffer (or RAM) until they are uploaded
  net.c, wifi.c         upload task; joining a known WiFi, scan, hotspot keepalive
  influx.c              upload over WiFi (HTTP) or through the phone, time reference
  jolt_report.c         live report to jolt
  power.c, led.c        voltage measurement, deep sleep, status LED
  ble_gatt.c            Bluetooth LE for the app: services, connection, pairing (protocol: ../7_ios_app/PROTOCOL.md)
  ble_tx.c, ble_cmd.c   values and state to the app; its commands (configuration, update, sniffer)
  ble_v2x.c             Car2X stream over Bluetooth
  ota.c                 firmware update over Bluetooth, with fallback to the old version
  v2x_radio.c           Car2X reception, shares the radio with WiFi and Bluetooth
  v2x_window.c          Car2X pauses for a WiFi upload window
  v2x_capture.c         capture build: frames into the free firmware slot, desk test
  webtest.c             CAN test build (sdkconfig.cantest): the test and its live status page on the chip's own WLAN
  sniff_ble.c           sniffer in the logger: listen only, every frame to the app over Bluetooth
  sniff.c, sniff.html   separate sniffer build: listen only (Y-cable), its own WiFi with a web page
components/core/v2x.c    Car2X decoder: ITS-G5 frames, CAM, following the own car (tested on the PC)
components/core/store.c  packed lines and the flash ring for a logger without card (tested on the PC)
partitions.csv          4 MB: two app slots of 1.69 MB each (update; the idle one extends "buf"), NVS, 512 kB flash buffer "buf"
tools/gen_profile.js    jolt profile → C
tools/gen_signals_swift.js  jolt profile → names/units for the app
tools/local_vals.js     readings added on top of jolt's profile (gps_alt), used by both generators
tools/gen_geoid.py      EGM96 (GeographicLib egm96-15.pgm) → components/core/geoid.c
tools/v2x_dump.py       reads the capture of the Car2X debug build off the logger
tools/ble_check.py      Bluetooth test from a PC: pair with PIN, status, config, update
test/host/              host tests against jolt's decoder baseline
CONFIG.TXT.example      settings for the SD card
```

The vehicle profile is **your `meb.js` from jolt, taken over unchanged**: same field names, same
order of calculation, same signal names (`soc_raw`, `voltage_v`, `current_a`, `odometer_km` …). jolt stays the
reference. After a change there:

```
node tools/gen_profile.js <jolt>/frontend/platforms/meb.js > components/core/profile_meb.c
```

The profile is compiled in and is not a file on the SD card. That way there is exactly one source (jolt),
and the generator stops on a broken profile instead of the logger silently reading nothing in the car.

## Building and flashing

ESP-IDF **v5.5 or newer** (built with v5.5.6).

```
idf.py -B build-logger -D SDKCONFIG=build-logger/sdkconfig set-target esp32c5 build
idf.py -B build-logger -p <port> flash monitor        # the Zero's USB-C, no adapter needed
```

**Flash once over USB.** This version has a new flash layout (`partitions.csv`: two app slots
for updates and the 512 kB flash buffer `buf`). `flash` rewrites bootloader, partition table and app. The settings
live on the card (or in NVS) and stay. From then on updates also work over Bluetooth from the app. A logger that
only gets updates over the air keeps its old table: it runs, but without a card it buffers only a few minutes in
RAM until it is flashed over USB once. The app slots are 1.69 MB; the firmware is about 1.6 MB, so the build fails
when it grows past that (`check_sizes.py`).

`sdkconfig.defaults` sets 4 MB flash – adjust in `menuconfig` if you have more.

## Sniffer (listening to OBDeleven & co.)

**In the logger, over Bluetooth (the usual way).** App → Logger → **CAN sniffer** → **Start listening**.
The logger stops reading the car, switches its CAN controller to listen-only and streams every frame to the
app, which decodes it (flow, DIDs, raw) and records it as candump in its Files folder. The iPhone keeps its
normal internet, so OBDeleven runs on the same phone at the same time; the app keeps recording while
OBDeleven is in front. The logger goes back to logging on **Stop listening**, after 5 minutes without the
app, or after 10 minutes with the car asleep (pin 16 between 6 V and `v_awake`), so it cannot drain the
12 V battery. Measured from a PC: 214 frames/s through Bluetooth without a gap
(`python tools/ble_check.py status --sniff 8000`); a 384-frame queue takes bursts, and frames that still do not
fit are reported as `sniff lost`. Protocol: `../7_ios_app/PROTOCOL.md`.

**Separate WLAN build** (below, e.g. for the MCP2515 breadboard): its own WLAN with a web panel, raw log
on the card.

A separate firmware variant that records what another diagnostic tool (e.g. OBDeleven) says over an
OBD Y-cable. The CAN controller runs **listen-only**: no ACK, no error frames, no requests of its own.
So the logger can neither disturb the bus nor wake the car. The only exception is the
**"Query car"** button: it asks the BMS once for the state of charge (`22 02 8C`, like the logger) and the
OCU for the car's GPS position (`17FC00BA`, `22 24 30`, from jolt's `meb.js`), and goes straight back to
listening. The result shows on the button and as a note in the flow. "request not
acknowledged" means nobody acknowledged the frame: check wiring, CAN-H/L or the bus.

```
idf.py -B build-sniff -D SDKCONFIG=build-sniff/sdkconfig -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.sniff" set-target esp32c5 build
idf.py -B build-sniff -p <port> flash
```

With an MCP2515 on the breadboard: `sdkconfig.defaults;sdkconfig.mcp2515;sdkconfig.sniff`. Wiring and case for it: `../6_sniffer/`.

**Usage:** join the WiFi `OBD2-Sniff` (password `obd2sniff`) with the phone, then open `http://192.168.4.1`.
Operate the OBDeleven from a second device, or switch between the apps.

- **Flow** shows request and response as one line, already reassembled (ISO-TP) and named
  (`ReadDID F190`, `WriteDID 0600`, `NRC 31 requestOutOfRange`). Write and control services (2E, 2F, 31, 27,
  session ≠ default …) have an orange background. TesterPresent is hidden by default.
- **Note** or **Mark** *before* you tap something in the app ("now daytime running lights off"). The note
  lands in the flow and on the card with a timestamp. Tap a line to take it into the note as a reference.
- **DIDs** lists every data value read or written per ECU with its last value.
  When a value changes, the line flashes and stays yellow. That is the quickest way to "which DID is
  this switch": flip the switch, let OBDeleven read again, look at the yellow line.
- Name ECUs and DIDs by tapping them. The names stay in the browser, "Save names" exports them
  as JSON, "Open files" reads them back.
- **Transcript** downloads the flow with notes as text.
- **Save recording** downloads everything received live (frames and notes) as one file. Without a
  card this is the recording; "Open files" reads it back.

**Card:** each start creates `SNIFF/Snnnnn.LOG` (all frames in candump format, readable by SavvyCAN,
python-can and can-utils) and `SNIFF/Snnnnn.TXT` (notes, same time base). Under **Files** they can be
downloaded directly over WiFi. Open the same page (`main/sniff.html`) in a browser on the PC and load both
files with "Open files"; it then shows the recording just like live. Times are seconds since
power-on; the phone's clock is recorded as a `#clock` note when it connects.

**Limits:** live, the page keeps the last 2048 frames. If it polls more slowly it shows "live missed";
the card still has everything. Request↔response pairing is learned (VW 11-bit like 710/77A follows no
fixed rule); with several open requests of the same service at once the first match can be wrong
and corrects itself with the next one. The sniffer never sleeps: unplug the Y-cable after the session.
The decoder is tested with `node test/host/sniff_test.cjs`.

## Car2X (optional, `car2x=1`)

Car2X is built into the normal logger image (`CONFIG_LOGGER_V2X=y`) and controlled at runtime by `car2x=0/1`
in `CONFIG.TXT` or the iOS app (**Settings → Car2X**). With `car2x=0` (default) the logger works as before:
OBD only, normal WiFi, no Car2X Bluetooth service.

With `car2x=1`, while the car moves the radio listens on the ITS-G5 control channel (5900 MHz, 802.11p,
receive only). Standing still for 15 s, once the flash buffer is `upload_fill_pct` full (default 80 %; 0 = at
every stop) - from `upload_force_pct` (default 90 %) also while moving - it hands the radio to the WLAN for an upload (at most every two minutes, reusing one TLS keep-alive connection for all batches), then goes back. The own car's CAMs become
`V` lines, table `cam` (position, speed, heading, acceleration, yaw rate, curvature, steering wheel,
brake/gas/ACC bits, lights, `tst` = GN time). The own car is the sender where OBD puts the car; it is
followed through its pseudonym changes (`components/core/v2x.c`).
At most one line per second goes into the upload buffer, plus one at once whenever the lights or the
brake/gas/ACC bits change (without a card the flash buffer takes about 3 hours of that; with the 512 kB of
`buf` alone about 43 minutes).
The Grafana dashboard shows the table in its "Car2X" row.

Over Bluetooth (`car2x=1`) it also streams every received frame in the format of V2X2MAP's receiver (service
`B6E57E90-12D8-4A47-9B21-3F0000000001`, only to a paired phone), so the V2X Map app works with the logger,
and the OBD2 Logger app shows its Car2X tab. `v2x own <mac>` lines tell the app which sender is the own car;
`v2x_ble_lost` counts frames a listening app missed. Because the ESP32-C5 shares one RF transceiver between
5.9 GHz 802.11p and 2.4 GHz Bluetooth, `v2x_radio.c` time-shares the radio while Bluetooth is enabled
(1230 ms Car2X / 500 ms BLE while advertising, ~71 % Car2X; 260 ms Car2X / 150 ms BLE while connected, ~62 %
Car2X; queued frames drain during each BLE window; `v2x_rx_pct` reports the actual receive share). When
`car2x` is toggled, the logger queues a GATT Service Changed indication so bonded iPhones refresh their
service list without re-pairing.

The normal image uses the unused OTA slot only as more flash buffer (see below). For raw pcap
debugging (`CONFIG_LOGGER_V2X_CAPTURE=y`, writes every frame to the free OTA slot and runs a 20-cycle desk
test; read with `python tools/v2x_dump.py COM4 drive.pcap`):

```
idf.py -B build-v2x -D SDKCONFIG=build-v2x/sdkconfig -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.v2x" build
```

The receive functions (`phy_11p_set`, `phy_change_channel`) are undocumented parts of the PHY library
in ESP-IDF 5.5.6 (as used by github.com/pit711/V2X2MAP); an IDF update may change them. Decoder tests:
`gcc -std=gnu11 -Icomponents/core/include -Itest/host test/host/test_v2x.c components/core/[a-z]*.c -lm`.

## Setting up

1. Format the microSD with FAT32, copy `CONFIG.TXT.example` as `CONFIG.TXT` to the root directory, fill it in.
2. Create a database in InfluxDB 3 and a token with write access. The tables are created on the
   first write.
3. **Bench test without a car:** plug in USB only. Without 12 V on pin 16 the logger runs in bench mode: it reads the
   configuration, connects to WiFi, tries an upload and reports the voltage every 5 s.
   The board's CAN transceiver has no power then – nothing is read.
4. In the car: plug in, ignition on. Green flashes on each polling round, blue when falling asleep, three red flashes at start = no card.

**Minimal set-up (only ESP32-C5-Zero + transceiver board on GP4/GP5, powered from USB).** Same firmware, same app:
- Without the voltage divider on GP1 the logger measures 0 V (a floating pin is detected with the internal pull-down).
- The transceiver is powered from the 3V3 pin. The logger detects it by the idle level of RXD and asks every 30 s
  whether a car answers. If it does, it runs as in the car (state `usb` in the app) but never sleeps. If the car
  stops answering for three rounds, it waits again.
- Without microSD the rounds wait packed in the flash buffer (a round shrinks about 4x: names become
  one byte, values that did not change are left out). It is a ring of 2.2 MB: the 512 kB partition `buf` plus
  1724 kB in the app slot that is not running (its first 4 kB sector marks it as buffer), roughly 22 hours of
  driving at a round every 5 s. **OTA rule:** an update needs that slot, so it is refused while lines in it are
  not uploaded ("data not uploaded yet"); upload first. The new firmware then takes the other slot, which ends
  the fallback to the old version once it is confirmed. Upload before flashing over USB too: it may overwrite the
  slot with lines in it. The rounds survive
  sleep and power loss and go out with the next upload; when the buffer is full, the oldest go first. To be timed
  they need a clock reference from the same power-on: a WiFi upload attempt, the app (it sends the phone's time
  when it connects) or the car's clock (OCU). Rounds of a power-on that got none of them are dropped. Live values, trips and charging in the app
  and the live report to jolt work as with a card. The app saves the settings in the ESP's flash (NVS); if a card
  is inserted later, its `CONFIG.TXT` applies again.
- Without 12 V pairing is always open.
- **A power-on means "the car was opened"**: the logger then asks for up to 2 min (1 min with Car2X) whether the car
  is switched on, and after that not again; with Car2X it still notices when the car is driven off. After a restart
  by the app, an update or a crash two rounds decide.

## Flow

- **Sleep:** every `sleep_check_s` (20 s) the chip wakes briefly and measures the voltage on pin 16 – without
  touching the CAN bus, because every request wakes the car (the same reasoning as `ATRV` in jolt).
- **Awake:** if the voltage is above `v_awake` (13.0 V, DC/DC running = car on or charging), it polls the due
  values every `interval_s` (5 s). State of charge first: if that does not answer, the round is aborted.
  A request that does not answer three times is then asked only every 12th round (about once a minute) until it answers again: some units wake a while after the car starts.
  Up to three values of a unit share one request (`22` with three identifiers), once each has answered on its own:
  5 requests instead of 12 in most rounds. An answer counts only if it holds exactly the values asked, each as long as
  before; otherwise the unit is asked one value at a time for the next 12 rounds, and nothing is missing.
- **A locked car is never asked**, a request can set off its alarm. Every round tells whether the car is on: its
  mode is "driving", and it drives, is in gear or its consumers draw at least 0.4 kW (`use_feed` in `session.c`).
  Two rounds a second apart that say otherwise end the asking; so do 5 min (`quiet_after_s`) in P, charging, and
  standing without an answer from the unit that knows gear and consumers. The sniffer ends it too, as the car
  may be locked by the time it stops.
  From then on nothing goes onto the bus, whatever the app wants. It starts again only by something that needs no
  request: the voltage at pin 16 going away and coming back, a power-on, or, with Car2X on, the car's own messages
  from the road: a sender that stays as loud as only the own car is for more than 250 m (so the first 300 m or so
  of such a drive are missing). A restart by the app does not start it. A trip stays open for
  `trip_gap_s`, so a short stop does not cut it in two. **Without Car2X the rest of a drive is missing** after a stop
  during which the car was switched off but the voltage (or the USB supply) stayed.
  Limits: when a locked car starts charging or tops up its 12 V battery, the voltage rises just like when it is switched
  on, and two rounds are asked before the mode tells them apart. On USB, a car that is opened but not switched on and locked again
  while its socket still has power is asked for the rest of the 1-2 min.
- **Upload:** a separate task looks for a known network every `upload_every_s` and uploads closed
  files. Before falling asleep (arriving home) it goes on for as long as the server takes data, at most 10 min;
  parked with data left it tries again every `pending_retry_s` (15 min).
  While the car is read and the app is connected and offers it, the uploads due every `upload_every_s` go
  **through the phone** instead: the logger hands each batch to the app over Bluetooth, the app sends it with the
  token entered in the app and returns the server's answer (`../7_ios_app/PROTOCOL.md`, "Upload through the
  phone"). The logger's tokens never leave it. That also works while Car2X has the radio. If the phone fails,
  WiFi is tried as before; an upload asked for ("Upload now", parking) always uses WiFi.

### Time

The logger has no real-time clock and usually no network in the car. Every line therefore gets the **device clock**
(keeps running in deep sleep, starts at 0 after a power loss). On every contact with the server it reads its
`Date` header and stores the pair device clock ↔ UTC in `SYNC.CSV`. While the car answers it also reads the car's
own clock (OCU `17FC00BA`, `22 22 B3`, UTC to the second) every 10 minutes (every 30 s until it gets one) and stores it the same way. On upload, times are converted linearly between
two such points, which compensates the drift of the internal oscillator. Accuracy: about ±1 s at the
reference points. Data from a power phase without any server contact, app connection or car clock cannot be dated and is put aside as
`.ORP`. A file the card cannot read to its end is set aside as `.BAD`.

## App and Bluetooth

The logger advertises over Bluetooth LE as `ble_name` (default `OBD2-Logger`) while it is awake:
with the car running, while charging, in bench mode and for 2 minutes after plugging in. While an app is connected
it does not fall asleep (at most 10 minutes after switching the car off). The LED then blinks cyan every 2 s.

- **Values:** after each polling round the app gets the same line that goes to the card, plus trips
  and charging sessions as soon as they are finished.
- **Fault codes:** `dtc` reads the stored codes of all control units (read only, nothing is cleared).
- **Upload and live report through the phone:** see *Upload* above and *Live report to jolt* below.
- **Configuration:** the app reads all keys with type and range, changes single values and has the
  logger rewrite `CONFIG.TXT`: comments and order stay, the old version is kept next to it as
  `CONFIG.BAK`. Takes effect after a restart. Passwords and tokens never leave the logger.
- **Security:** commands, values and every other message only over an encrypted connection paired with a PIN
  (LE Secure Connections).
  New iPhones can only pair during the first 5 minutes after plugging in and in bench mode. **Change the
  default `ble_pin=123456`.**
- **Update:** the app sends `build-logger/obd2logger.bin`. The logger checks length, SHA-256 and that it is a
  logger firmware, writes it to the free app slot and boots from it after the restart. If the new
  version does not get as far as having Bluetooth up, the bootloader starts the old one again.

`ble=0` in `CONFIG.TXT` turns Bluetooth off completely.

From a Windows/Linux/macOS PC: `python tools/ble_check.py` (needs `bleak`; pairs with the PIN by itself on Windows,
`--repair` drops an old bond), for example `python tools/ble_check.py status config` or `--ota build-logger/obd2logger.bin`.

## Live report to jolt

With `jolt_url` and `jolt_token` (the vehicle's logger token from jolt) the logger sends the latest point to
`POST /api/live/report` every `jolt_every_s` (15 s): position from the car's GPS, state of charge, speed,
outside temperature, charging yes/no. While the app is connected and offers jolt, the report goes through the
phone: the logger sends it without a token and the app fills in its own, so the logger's token stays in the logger
(`jolt_url` is still needed there). Otherwise it only happens while WiFi is connected anyway (the phone's hotspot
in the car); the logger does not look for a network for jolt. Without a GPS fix or state of charge nothing is sent,
because jolt requires both. If jolt is not recording a trip at the moment, it answers "not recorded", which is not an error.
If jolt rejects the logger's token (401), the logger stops until the next start so jolt does not block it; a 401
through the phone concerns the app's token, and the app then stops offering jolt. The
app shows under *Logger* when the last report arrived.

## Data in InfluxDB 3

All tables carry the `vehicle` tag.

| Table | Timestamp | Fields |
|---|---|---|
| `signals` | time of measurement | all values from the profile under their jolt names, plus `soc_bms_pct`, `soc_pct` (displayed state of charge, `bms·51/46−6.4`), `power_kw`, `vbat_v`; every 7th round `round_ms` (how long reading took). The car's GPS as `gps_lat`/`gps_lon` (6 decimals) and `gps_alt` (m above sea level) |
| `trips` | start of trip | `duration_s`, `soc_start`, `soc_end`, `odo_start`, `odo_end`, `distance_km`, `energy_kwh` (net, from the energy counters), `recup_kwh`, `kwh_per_100km`, `speed_max_kmh`, `climb_m` and `descent_m` (from `gps_alt`, steps under 3 m left out), `recup_eff_pct` (what reached the battery while braking, of the power at the motor shaft), `outside_temp_c`, with GPS `lat_start`, `lon_start`, `lat_end`, `lon_end` |
| `charges` | start of charging | `duration_s`, `soc_start`, `soc_end`, `energy_kwh` (into the battery, from the charge counter), `power_max_kw`, `power_avg_kw`, `dc` (1 at > 12.5 kW), `outside_temp_c`, with GPS `lat`, `lon` (charging location) |
| `uploads` | start of the upload | `batches`, `ms` (upload duration), `heap_min_kb`, `road` (1 = a WLAN window on the road). Arrives with the following upload |

**GPS** comes from the car itself: telematics ECU (OCU, `17FC00BA`), `22 24 30`, two strings like
`48°46'33.6"N`. Request and conversion are taken from jolt's current `meb.js`. A failure does no harm:
if the OCU does not answer three times, the request is asked only about once a minute until it answers again.
The two bytes after the strings are the height above the WGS84 ellipsoid + 501 m (0 = none; as in evDash's ID.3
decoder). `gps_alt` subtracts the EGM96 geoid (~48 m in southern Germany) from a 2° table, like a GPS chip does:
error of the table ≤ 3 m in Germany, ≤ 9 m in Europe; the GPS height itself is good to about ±10 m.
Checked twice at the car against an iPhone (~400 m → 412 m, ~380 m → 378–384 m).

```sql
-- latest trips
SELECT time, distance_km, energy_kwh, kwh_per_100km, soc_start, soc_end FROM trips ORDER BY time DESC LIMIT 20;
-- charging curve of one session
SELECT time, soc_pct, power_kw FROM signals
WHERE time BETWEEN '2026-11-12T08:00:00Z' AND '2026-11-12T09:00:00Z' ORDER BY time;
```

A trip ends after `trip_gap_s` of standstill, when charging starts or when the car falls asleep. A charging session
starts when more than 1 A flows into the battery for two rounds while standing still, and ends after 2 min without charging current.
Since 1.3.1 a charging car is not asked any more (it is usually locked), so no new `charges` appear.

## Test status

**Checked**

- Decoding, ISO-TP reassembly and UDS acknowledgement against jolt's `tools/fixtures/meb_platform_baseline.json`:
  534 responses (445 of them multi-frame), all values identical to jolt's decoder. Plus the response
  `04 62 02 8C B4` confirmed on the car → 72.0 % gross / 73.4 % displayed.
- Time mapping, `Date` parser, line protocol output, trip/charge detection with start, destination and charging location
  in a simulated sequence (drive → traffic light → charge → park). `make -C test/host JOLT=<path to jolt>`
  runs these, the Car2X decoder tests and the sniffer page's test.
- When the car may be asked: the real main loop (`app_main.c`, `obd_round.c`, `trips.c`) against a simulated car with
  alarm (`test/host/test_app.c`): parking, locking, charging, short stops, restarts, uploads, on USB and on 12 V.
- The network task (`net.c`, `influx.c`, `jolt_report.c`) against a simulated phone, WiFi and Car2X
  (`test/host/test_net.c`): when uploads and reports go through the phone, when over WiFi, and that a running phone
  upload is given up at once. The Bluetooth side (`ble_tx.c`) is built, not simulated.
- GPS decoding like jolt's `gpsDms`: north/south/east/west, no fix (empty or 0/0), minutes ≥ 60. Altitude from a
  recorded answer of the car, geoid table at its edges, no altitude (0 or answer too short).
- Configuration: range checks, values too long, control characters, secrets masked, and rewriting `CONFIG.TXT`
  with comments, duplicate keys and reading back all fields.
- Build of all variants (logger, sniffer TWAI/MCP2515, CAN test) with ESP-IDF v5.5.6, without warnings.
- App protocol (lines across several notifications, all messages, input checks, update window) with the
  Swift toolchain on the PC: `sh ../7_ios_app/pc_check/typecheck.sh`. The app itself is built and tested by GitHub Actions.
- On the mock-up: boot without a card, 0 V detection, transceiver detection, pairing with PIN, saving settings to
  NVS across a restart, update over Bluetooth with confirmation of the new version.
- In the car, with the mock-up on USB: polling, GPS, trips, uploads over WiFi, Car2X, the iPhone app. `current_a` is negative
  when driving and positive when recuperating, as charge detection (`CHARGE_A` in `session.c`) assumes.

**Not checked – watch out with the carrier board**

1. **11-bit ECUs** (climate, `AKKU11`, charger): marked as unconfirmed in jolt.
2. **Wake and sleep behaviour.** `v_awake` is an assumption, and so is that a locked car puts up with two rounds of
   requests when it starts charging or tops up its 12 V battery. Watch the alarm and the 12 V battery during the first days.
3. **SD upload path** (files, pointer, rotation) and rewriting `CONFIG.TXT` on the card only run
   on the device and are untested.
4. **Stricter parsing.** A value out of range (e.g. `interval_s=0`) used to be clamped to the limit;
   now the default stays and the log reports the line.

## Deliberately left out

- No raw CAN recording. There is no traffic to listen to on the MEB's OBD socket anyway.
- If InfluxDB answers 400 (part of a batch rejected, e.g. type conflict), the batch is not retried.
  With `keep_files=1` the files stay on the card as `.DON`.
- If power is lost in the middle of a trip, its line in `trips` is missing; the `signals` are there.
