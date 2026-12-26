# iOS app for the OBD2 logger

A plain SwiftUI app (iOS 17). It connects to the logger over Bluetooth, shows the current values
and changes the configuration. The protocol is described in [PROTOCOL.md](PROTOCOL.md).

**Status:** GitHub Actions builds the app and runs the protocol tests on every push. The protocol part is also
checked on the PC (`pc_check/`). The app runs from TestFlight on an iPhone against the logger mock-up in the car.

## What the app does

- **Car:** state of charge as a ring, range and the power in words (charging, using, regenerating); old values
  are greyed and say how old they are. While charging: power, time to 80 % and 100 %, charge limit. A line says
  whether a trip or charge is being recorded (and since when), then speed, auxiliary load and temperatures while
  driving, else temperatures, 12 V and odometer. The **Battery** page has cells, module temperatures, power,
  12 V and totals. A map shows where the car is; a tap opens walking directions in Apple Maps.
- **Trips:** trips and charging sessions by month, filtered by kind, with this month's totals, a page with all
  months, the cost at a price per kWh you enter, and a CSV export. Each one has its page with a map. The logger
  keeps its last eight and hands them over on every connect, so they arrive without a card and when the phone
  was gone as they ended. The app keeps them.
- **Values:** all values the app knows, grouped by control unit, searchable. Names and units come from jolt's
  `meb.js` (English titles in `3_firmware/tools/signal_titles_en.json`). Each value has its age and a history
  chart. "Not answered" lists values the car did not deliver lately, and why.
- **Logger:** state in plain words, WiFi, last upload, data waiting (with the buffer fill without a card), lost
  lines and failed uploads with what to do, "Upload now", and the way to the pages below. **Recorded data:**
  every line the logger sent while connected, one file per day for 60 days (Files app → OBD2 Logger → Logs),
  for working on the app without the card's files. Settings lines are left out, they carry passwords.
- **Settings** (Logger tab): every line of `CONFIG.TXT`, grouped by task: WiFi networks, Car2X, upload, jolt,
  Bluetooth, and an *Advanced* page. Type and allowed range come from the logger, the app checks before sending.
  Passwords, tokens and the PIN are never shown, only "set"; a stored one can be removed. Saving writes the card
  (comments stay, old version as `CONFIG.BAK`; without a card the logger's flash), then the logger restarts.
  *Search for networks* lets the logger search and lists what it sees; picking one copies the name exactly (an
  iPhone hotspot only shows while Settings › Personal Hotspot is open, and needs Maximize Compatibility: on
  5 GHz the logger loses it seconds after joining). Leaving with unsaved changes and turning Bluetooth off ask first.
- **Phone upload** (Logger tab): while driving, the logger hands its InfluxDB and jolt uploads to the app over
  Bluetooth and the app sends them over the phone's internet (mobile data), even in the background with the phone
  locked. Tokens are entered in the app and kept in the Keychain; only `https://` servers are offered. After
  parking, the logger uses WiFi as before.
- **Fault codes** (Logger tab): reads the control units' stored codes and shares them as text. Nothing is cleared.
- **Firmware** (Logger tab): **update over Bluetooth** from the release `firmware-latest` (built by
  `.github/workflows/firmware.yml`, its title is the version; no GitHub account needed) or from a file.
  *Offer test versions* also looks at `firmware-beta`, which the same workflow fills when started by hand on a branch;
  the one published last is offered.
  Installing asks first; the screen stays on while the update is sent.
- **Diagnosis** (Logger tab): voltage at pin 16, uptime, memory, why the logger last started, the latest
  messages, restart.
- **CAN sniffer** (in the Logger tab): with the logger and OBDeleven on an OBD Y-cable, the logger listens
  and the app shows what OBDeleven does. **Flow** pairs every request with its answer (ISO-TP reassembled,
  services and error codes named, writes in orange). **DIDs** collects every value read or written per
  control unit and turns yellow when one changes. **Raw** shows the frames. Notes and marks ("now tapping
  daytime running lights") go between the lines. Control units and DIDs can be named; the names stay on the
  iPhone. Every session is saved as a candump file (Files app → OBD2 Logger → Sniffs), which SavvyCAN or
  the WLAN sniffer's panel open too. The app keeps recording in the background, so OBDeleven can be in front.

- **Car2X** (only with `car2x=1`, *Logger → Settings → Car2X*): a live map of everything the logger hears over ITS-G5:
  cars with heading, brake and indicators, emergency vehicles, hazard warnings, traffic lights. The own car is
  marked (the logger knows it from OBD). Tapping a sender shows every decoded value. The decoder comes from
  [v2x2map-ios](https://github.com/Cali1205/v2x2map-ios) (MIT, `OBD2Logger/Car2X/LICENSE-v2x2map.txt`); that
  app works with the logger too.

The app reconnects by itself as soon as the logger is in range and awake.

## Building

**Without a Mac:** GitHub builds and tests the app on every push and uploads it to TestFlight at the push of a
button. How to set that up once is in [TESTFLIGHT.md](TESTFLIGHT.md). The app icon is drawn by `tools/make_icon.py`.

**With a Mac:** requires a Mac with Xcode 15 or newer and an iPhone with iOS 17 or newer. A free Apple ID is enough
for your own device; the app then runs for 7 days and has to be installed again after that.

```
brew install xcodegen
cd 7_ios_app
xcodegen generate
open OBD2Logger.xcodeproj
```

In Xcode choose your team under *Signing & Capabilities*. If Xcode complains, change the bundle ID
`de.obd2logger.app` to something of your own. Then pick the iPhone as the destination and run.

Without XcodeGen it works by hand too: in Xcode create a new iOS app project "OBD2Logger" (SwiftUI), delete the
generated `ContentView.swift` and the app file, drag the `OBD2Logger/` folder in and add the key
`NSBluetoothAlwaysUsageDescription` with a sentence under *Info*.

Checking without a Mac (Windows/Linux with Swift): `sh pc_check/typecheck.sh`.

## First connection

1. Plug the logger in. From now on you have **5 minutes to pair**. If the car is off, the logger
   waits 2 minutes for the app before it sleeps. In bench mode (USB only) pairing always works.
2. Open the app. The logger appears in the list, tap it.
3. iOS asks for the PIN: `ble_pin` from `CONFIG.TXT`, default **123456**. Change the PIN in the
   app under *Logger → Settings → Bluetooth*.

After that the iPhone always reconnects by itself, without a PIN. Another iPhone can only be added after
plugging the logger in again.

**Pairing broken** (logger reflashed, message "Pairing failed"): in the iOS settings under
Bluetooth tap the logger, "Forget This Device", plug the logger in again, pair again.

## Firmware update

Get `3_firmware/build-logger/obd2logger.bin` onto the iPhone (AirDrop, iCloud Drive, Files app). Then
*Logger → Firmware → Install from a file …* and choose the file. About 1.6 MB take a few minutes depending on the iPhone.
Then "Restart now". If the new firmware does not start cleanly, the logger
goes back to the old one by itself.

The first time, the firmware with the new flash layout (two app slots) has to be flashed **over USB**.
From then on it works over Bluetooth.

## Files

| File | Contents |
|---|---|
| `OBD2Logger/Link/LoggerLink.swift` | the connection: scanning, pairing, reconnecting, state restoration, commands, update pumping |
| `OBD2Logger/Link/PhoneUploader.swift`, `Keychain.swift` | forwarding uploads over the phone's internet while driving; Keychain storage for tokens |
| `OBD2Logger/Model/PhoneUpload.swift` | pure upload relay logic: request assembly, origin check, token injection, reply formatting |
| `OBD2Logger/Model/LoggerSession.swift` | what the logger told us, and the handling of every message (no Bluetooth) |
| `OBD2Logger/Model/LoggerProtocol.swift` | assembling lines, parsing messages, checking input, update window |
| `OBD2Logger/Model/LoggerState.swift`, `OtaState.swift` | typed logger state, miss reasons, config replies, update state |
| `OBD2Logger/Model/SignalStore.swift` | newest values and 30 minutes of history, the last known state across launches |
| `OBD2Logger/Model/ConfigDraft.swift` | changes and problems of edited settings |
| `OBD2Logger/Model/FaultCode.swift` | fault codes, their status bits and the text to share |
| `OBD2Logger/Model/TripStats.swift`, `ChargeEstimate.swift` | sums per month and CSV export; time to a charge level |
| `OBD2Logger/Model/CarSummary.swift` | the wording of the daily screens: ages, power, charging, battery, session and month sections |
| `OBD2Logger/Model/Signals.swift` | **generated** from jolt's `meb.js`: `node ../3_firmware/tools/gen_signals_swift.js <jolt>/frontend/platforms/meb.js > OBD2Logger/Model/Signals.swift` |
| `OBD2Logger/Model/ConfigCatalog.swift` | labels and help texts of the settings |
| `OBD2Logger/Model/SniffDecoder.swift` | the sniffer's UDS decoder, a port of the one in `3_firmware/main/sniff.html` |
| `OBD2Logger/Link/GitHubFirmware.swift` | newest firmware release on GitHub and its download |
| `OBD2Logger/Link/DataLog.swift` | the day files in Documents/Logs and the kept trips and charges |
| `OBD2Logger/Link/Sniffer.swift` | a sniffer session: decoding in batches, recording file, notes, names |
| `OBD2Logger/Car2X/` | the ITS-G5 decoder and the frame stream behind the Car2X tab |
| `OBD2Logger/Views/` | one file per screen; the sniffer in `Views/Sniffer/` |
| `OBD2LoggerTests/` | XCTest for the protocol part (in Xcode: Cmd-U) |
| `pc_check/` | checks without Xcode of everything but Bluetooth and the views (also the sniffer decoder against the panel's test capture), plus the type check of the connection |
