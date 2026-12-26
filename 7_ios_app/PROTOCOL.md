# Bluetooth protocol logger ↔ app

Applies to the firmware from this version on (`3_firmware/main/ble_*.c`, `ota.c`) and the app in this folder.
Built like the Nordic UART service: text lines in both directions. That is why the logger can also be operated
without the app from a generic BLE app such as nRF Connect or LightBlue, for example for troubleshooting.

## Service

| UUID | Role | Properties |
|---|---|---|
| `0BD20001-C5A1-4E2B-9F6D-3A7C1E0B5D01` | service, advertised | |
| `0BD20002-…` (RX) | commands to the logger | write, write without response, encrypted + authenticated |
| `0BD20003-…` (TX) | messages from the logger | notify (subscribing needs a paired link); read (returns the state and triggers pairing) |
| `0BD20004-…` (OTA) | firmware bytes | write without response, encrypted + authenticated |

Advertised name: `ble_name` from `CONFIG.TXT` (default `OBD2-Logger`).

**Pairing.** LE Secure Connections with passkey. The logger has no display and sets the PIN `ble_pin` from
`CONFIG.TXT` (default `123456`). The iPhone asks for it on the first protected access. Pairing is only possible
during the first **5 minutes after plugging in** the logger, and at any time in bench mode (USB only). A
paired iPhone always connects after that. If the logger was reflashed and the bond is gone, the device has to be
"forgotten" in the iOS settings under Bluetooth.

## Lines

Every message ends with `\n` and can be spread across several notifications (MTU). The receiver assembles up
to the end of the line. One write to RX may contain several commands, separated by `\n`.

### App → logger

| Command | Response |
|---|---|
| `hello` | `hello <fw> <name>`, then `status …` and the latest `live` line |
| `status` | `status {json}` |
| `config` | `meta …` and `cfg …` per key, at the end `cfg-end saved\|unsaved` |
| `set <key>=<value>` | `ok set <key>` or `err set <key> unknown key\|value not allowed` |
| `discard` | `ok discard` (drop pending changes) |
| `save` | `ok save restart to apply`, `ok save nothing changed` or `err save …` |
| `upload` | `ok upload started`, after the attempt `status …` |
| `time <unix_ms>` | `ok time` or `err time`: the phone's clock, sent after `hello`; times the rounds of a drive without WiFi |
| `relay <servers>` | `ok relay`: the app takes data to these servers, `influx` and `jolt` separated by a blank; none = not any more. Sent after `hello`, forgotten with the connection. See *Upload through the phone* |
| `up <id> <status> <answer>` | none: how the server answered a request the logger handed over |
| `wifi scan` | `wifi <rssi> <channel> <security> <ssid>` per network the logger sees (both bands), then `wifi-end <count>` |
| `dtc` | `ok dtc start`, then the fault codes (below), or `err dtc car not reachable` / `err dtc busy` |
| `reboot` | `ok reboot`, then the logger disconnects |
| `ota begin <bytes> <sha256>` | `ok ota ready <window>` or `err ota <reason>` |
| `ota cancel` | `ok ota cancel` |
| `sniff start` | `ok sniff start`; once the logger listens, `status` with state `sniff`, then `c …` lines |
| `sniff stop` | `ok sniff stop`; the logger goes back to reading the car |
| `sniff test <n>` | bench test while sniffing: the logger streams n made-up frames (`tools/ble_check.py --sniff`) |

`set` changes a pending copy; only `save` writes `CONFIG.TXT` (comments and order stay, `CONFIG.BAK` is
created first). It takes effect after `reboot`. Secret fields (passwords, tokens, PIN) come back as `***`
when they are set. A `set` with `***` leaves them unchanged.

### Logger → app

```
hello 1.2.0 OBD2-Logger
status {"state":"active","vbat":14.21,"pending":true,"wifi":"","upload_s":-1,"jolt_s":-1,"uptime_s":5321,
        "rounds":118,"fw":"1.2.0","heap":81234,"pairing":false,"vehicle":"idbuzz","card":true,…,"store":"card","buf_pct":-1,"lost":0,
        "upload_err":"","reset":"power-on"}
live 5321000 gps_lat=48.776,gps_lon=9.180611,soc_raw=180,voltage_v=398.5,current_a=-12.31,…,soc_pct=73.426,power_kw=-4.905,vbat_v=14.21
trip 4120000 duration_s=1200i,soc_start=80,soc_end=75,…,lat_start=48.01,lon_start=9.12,lat_end=48.24,lon_end=9.12
charge 6100000 duration_s=1800i,…,dc=1i,lat=48.24,lon=9.12
trip 4120000 duration_s=1200i,…,lon_end=9.12,ago_s=5400
miss 5321000 outside_temp_c=none-dropped,vin=refused
meta interval_s int 1 3600 0
cfg interval_s=5
cfg-end saved
ok set interval_s
err set interval_s value not allowed
ota at 40960
ok ota done 1.3.0
err ota checksum does not match
dtc BMS 1
dtc-code BMS 0A1F00 08
dtc CLIMATE none
dtc-end 1 1
v2x own 02:11:22:33:44:55
c 12.345678 17FC0076#0322F19055555555
sniff lost 12
sniff off car asleep
```

- `live`, `trip`, `charge`: device clock in ms, then the field list as in InfluxDB (names from jolt's `meb.js`).
  Integers carry a trailing `i`. `live` comes after every polling round, so about every 5 s.
- `trip` and `charge` lines end with `start_utc_s=<unix seconds>i`, the date of their start, if the logger has
  known the time since it was plugged in. Live and replayed lines carry the same value; a replay has it before
  `ago_s`. It is only for the app, not in InfluxDB or on the card.
- The logger keeps its last 8 `trip` and `charge` lines in flash and sends them again after every `hello`,
  oldest first, card or not. Replayed lines that began since the last power-on end with `ago_s`, the seconds
  since they began; the app recognises one it already has by the fields without `ago_s` and `start_utc_s`.
  A trip or charge cut short by a power loss (logger on a USB socket the car switches off) is kept every
  30 s while it runs and closed at the next start; it then comes as one of these replayed lines.
- `miss <dev_ms> <value>=<why>,…`: before a `live`, the values of that round that came without an answer:
  `none` (no answer in time), `refused` (negative response), `txfail` (could not send). `-dropped` means the
  logger asks for it only about once a minute after three misses in a row. Only over Bluetooth, not on the card.
- `dtc` reads the stored fault codes of every control unit (UDS `19 02 0D`: active, pending, confirmed);
  nothing is cleared. Per unit `dtc <name> <count>` followed by `dtc-code <name> <code> <status>` per code (6 and 2
  hex digits, ISO 14229 status bits), or `dtc <name> none` (no answer, or the request did not go out) or
  `dtc <name> refused` (negative response); at the end `dtc-end <codes> <units answered>`. It runs between two
  rounds, in the states `active` and `usb`. `err dtc busy` while sniffing, during an update or before
  a restart; `err dtc car not reachable` in other states, or if the logger stops reading the car first.
- `v2x own <mac>`: with `car2x=1`, about every 10 s while driving: which Car2X sender is the own car.
- `status.state`: `boot`, `setup` (after plugging in, car off, waiting for the app), `active` (polling),
  `quiet` (the car is or may be off and locked: nothing is asked), `sleep` (about to fall asleep), `bench` (on USB without 12 V, no car on the bus),
  `usb` (on USB without 12 V, reading a car through a separately powered transceiver; never sleeps),
  `sniff` (listen-only, every frame goes to the app).
- `c <seconds> <id>#<data>`: one CAN frame while sniffing; seconds since sniffing started (µs resolution),
  identifier in hex (8 digits = 29 bit), up to 8 data bytes. Several per notification.
- `sniff lost <n>`: frames so far that did not fit through Bluetooth (the logger's queue overflowed).
- `sniff off <reason>`: sniffing ended without the app asking: `app gone` (no connection for 5 minutes),
  `car asleep` (pin 16 between 6 V and `v_awake` for 10 minutes), `CAN did not start`.
- `status.card`: `false` without microSD. `save` then writes the settings to the logger's flash (NVS) instead
  of `CONFIG.TXT`.
- `status.store`: where rounds wait for the upload. `card`; `flash` (no card: packed in a 512 kB flash buffer,
  about 5 hours of driving, survives power loss); `ram` (no card and a partition table from before the flash
  buffer: a few minutes, lost on sleep). `pending` is `true` while anything there has not gone out.
- `status.upload_s`: seconds since the last complete upload, `-1` = none since the start.
  `status.jolt_s` likewise for the last live report jolt accepted.
- `status.wifi_err`: why the last WiFi attempt failed (`<ssid>: password wrong?`, `none of the known WiFis
  in sight …`), empty after a success.
- `status.trip_s` / `status.charge_s`: seconds the running trip or charge has lasted, `-1` = none. The
  status is sent again whenever one starts or ends.
- `status.buf_pct`: how full the flash buffer is with waiting lines, `-1` if it is not used (card, or RAM only). `status.lost`: stored
  lines lost since the logger started (overwritten before upload, dropped from the RAM buffer, too long, or a
  failed card write).
- `status.upload_err`: why the last upload failed (`HTTP 401`, `HTTP 400: <start of the answer>`, `no
  connection to the server`), empty after a success and before the first try.
- `status.reset`: why the logger last started: `power-on`, `sleep`, `restart`, `crash`, `brownout`, `watchdog`.
- `meta <key> <str|int|real> <min> <max> <secret 0|1>`: for `str`, `max` is the maximum length and `min 1`
  means "must not be empty".

## Upload through the phone

While the logger reads the car (states `active` and `usb`) and the app has sent `relay`, the logger hands its requests to
the app instead of looking for a WiFi. In every other state, and when the phone fails, it uses WiFi as before.

```
up 17 influx https://influx.example.org/api/v3/write_lp?db=car&precision=millisecond&no_sync=true
+signals,vehicle=idbuzz soc_raw=180,voltage_v=398.5 1766740000000
+cam,vehicle=idbuzz speed=13.9 1766740000400
up-end 17 109
```

- `up <id> <influx|jolt> <url>` begins a request, each `+` line is one line of the body, `up-end <id> <bytes>` ends it. Other
  lines (`live`, `status`, …) may come in between. The body is the text after every `+`, each with a `\n`; `<bytes>` is its
  length. If it differs, something got lost on the way: the app sends nothing to the server and answers `up 17 -2 incomplete`.
- The app sends the body with POST and answers `up <id> <status> <answer>`: the HTTP status and the first 90 bytes of the
  server's answer without line breaks (from the words `partial write` on, if they are in it), or `-1 <why>` if
  there was none. The logger waits 20 s and takes a batch as uploaded only by the rule it uses itself; everything else
  stays and goes out later. An answer with another id is ignored.
- A redirect is not followed, its status goes back as it is: the data would be lost on the way.
- One request at a time. A new `up` replaces an unfinished one.
- **The logger never sends a token**, the user enters them in the app: `influx` goes out with `Authorization: Bearer <token>`;
  in the body of `jolt`, which is JSON, the app fills in the empty `"token":""`. A token belongs to the server it was
  entered for: for another scheme, host or port the app sends nothing and answers `up 17 -2 other server`.
- After a 401 from jolt the app leaves `jolt` out of `relay` until a new token is entered: jolt throttles repeated attempts.

## Firmware update

1. App: `ota begin <bytes> <sha256 hex>` with the `obd2logger.bin` from `build-logger/`.
2. Logger: `ok ota ready 8192`. The app writes the file raw to OTA, in chunks of at most MTU − 3 bytes,
   and never keeps more than 8192 bytes outstanding beyond the last reported `ota at <n>`.
3. Logger: `ota at <n>` every 4 KB, at the end `ok ota done <version>`. Then `reboot`.
4. The new image boots once on trial. If it reaches `app_main` it stays; if it crashes before that, the
   bootloader starts the old version again.

If the connection drops, the logger discards the half image. The running firmware is not touched.

**Staying awake.** While an app is connected, the logger does not fall asleep, for at most 10 minutes after the
car is switched off. After plugging in it also waits 2 minutes for a connection, even when the car is off.
That way it can be set up without the car running.
