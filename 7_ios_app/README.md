# iOS app for the OBD2 logger

A plain SwiftUI app (iOS 17). It connects to the logger over Bluetooth, shows the current values
and changes the configuration. The protocol is described in [PROTOCOL.md](PROTOCOL.md).

**Status:** GitHub Actions builds the app and runs the protocol tests on every push. The protocol part is also
checked on the PC (`pc_check/`, 21 checks). The app has not run against a real logger on an iPhone yet.

## What the app does

- **Car:** state of charge as a ring with power (charging or using), range, speed, HV voltage and current,
  battery and outside temperature, 12 V, odometer. If the car reports its GPS position, a map shows the
  location. Each tile opens the history of the last 30 minutes.
- **Values:** all values of the latest polling round, grouped by ECU, searchable. Names and
  units come from jolt's `meb.js` (English titles in `3_firmware/tools/signal_titles_en.json`). Each value has a history chart.
- **Trips:** trips and charging sessions the logger finishes while the app is connected, with
  distance, energy, consumption and start and destination on the map. The full history is in InfluxDB.
- **Settings:** every line of `CONFIG.TXT`. Type and allowed range come from the logger, the app checks
  before sending. Passwords, tokens and the PIN are never shown, only "set". Saving writes the card
  (comments stay, old version as `CONFIG.BAK`; without a card the logger's flash), then the logger restarts.
- **Logger:** state (reading, resting, bench mode …), WiFi, last upload, files waiting, "Upload now",
  restart, **firmware update over Bluetooth** and the latest messages for troubleshooting.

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
   app under *Settings → Bluetooth*.

After that the iPhone always reconnects by itself, without a PIN. Another iPhone can only be added after
plugging the logger in again.

**Pairing broken** (logger reflashed, message "Pairing failed"): in the iOS settings under
Bluetooth tap the logger, "Forget This Device", plug the logger in again, pair again.

## Firmware update

Get `3_firmware/build-logger/obd2logger.bin` onto the iPhone (AirDrop, iCloud Drive, Files app). Then
*Logger → Install update …* and choose the file. About 1.6 MB take a few minutes depending on the iPhone.
Then "Restart with the new version". If the new firmware does not start cleanly, the logger
goes back to the old one by itself.

The first time, the firmware with the new flash layout (two app slots) has to be flashed **over USB**.
From then on it works over Bluetooth.

## Files

| File | Contents |
|---|---|
| `OBD2Logger/Link/LoggerLink.swift` | the connection: scanning, pairing, reconnecting, commands, update |
| `OBD2Logger/Model/LoggerProtocol.swift` | assembling lines, parsing messages, checking input, update window |
| `OBD2Logger/Model/Signals.swift` | **generated** from jolt's `meb.js`: `node ../3_firmware/tools/gen_signals_swift.js <jolt>/frontend/platforms/meb.js > OBD2Logger/Model/Signals.swift` |
| `OBD2Logger/Model/ConfigCatalog.swift` | labels and help texts of the settings |
| `OBD2Logger/Views/` | the five tabs |
| `OBD2LoggerTests/` | XCTest for the protocol part (in Xcode: Cmd-U) |
| `pc_check/` | the same checks without Xcode, plus the type check of the connection |
