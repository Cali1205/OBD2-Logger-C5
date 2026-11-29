# iOS-App für den OBD2-Logger

Eine schlichte SwiftUI-App (iOS 17). Sie verbindet sich per Bluetooth mit dem Logger, zeigt die aktuellen Werte
und ändert die Konfiguration auf der Karte. Das Protokoll steht in [PROTOKOLL.md](PROTOKOLL.md).

**Stand:** Der Protokollteil ist auf dem PC gebaut und geprüft (`pc_check/`, 21 Prüfungen). Die
Bluetooth-Schicht ist gegen eine nachgebaute CoreBluetooth-Schnittstelle typgeprüft. Die Oberfläche
(SwiftUI) ist **noch nie kompiliert worden**: Auf diesem Rechner gibt es kein Xcode. Beim ersten Bauen in Xcode
können einzelne Tippfehler auftauchen, die Xcode dann direkt anzeigt.

## Was die App kann

- **Auto:** Ladestand als Ring mit Leistung (lädt oder verbraucht), Reichweite, Tempo, HV-Spannung und -Strom,
  Akku- und Außentemperatur, 12 V, Kilometerstand. Liefert das Auto seine GPS-Position, zeigt eine Karte den
  Standort. Jede Kachel öffnet den Verlauf der letzten 30 Minuten.
- **Werte:** alle Werte der letzten Abfragerunde, nach Steuergerät gruppiert, durchsuchbar. Die Namen und
  Einheiten kommen aus jolts `meb.js`. Jeder Wert hat einen Verlauf als Diagramm.
- **Fahrten:** Fahrten und Ladevorgänge, die der Logger abschließt, solange die App verbunden ist, mit
  Strecke, Energie, Verbrauch und Start und Ziel auf der Karte. Die vollständige Historie liegt in InfluxDB.
- **Einstellungen:** jede Zeile der `CONFIG.TXT`. Typ und erlaubter Bereich kommen vom Logger, die App prüft
  vor dem Senden. Passwörter, Token und PIN werden nie angezeigt, nur „gesetzt“. Speichern schreibt die Karte
  (Kommentare bleiben, alte Fassung als `CONFIG.BAK`), danach Neustart des Loggers.
- **Logger:** Zustand (liest, ruht, Tischmodus …), WLAN, letzter Upload, wartende Dateien, „Jetzt hochladen“,
  Neustart, **Firmware-Update per Bluetooth** und die letzten Meldungen zur Fehlersuche.

Die App verbindet sich von selbst wieder, sobald der Logger in Reichweite ist und wach ist.

## Bauen

**Ohne Mac:** GitHub baut und testet die App bei jedem Push und lädt sie auf Knopfdruck zu TestFlight hoch. Wie
das einmal eingerichtet wird, steht in [TESTFLIGHT.md](TESTFLIGHT.md). Das App-Icon zeichnet `tools/make_icon.py`.

**Mit Mac:** Voraussetzung: ein Mac mit Xcode 15 oder neuer, ein iPhone mit iOS 17 oder neuer. Eine kostenlose Apple-ID genügt
für das eigene Gerät; die App läuft dann 7 Tage und muss danach neu aufgespielt werden.

```
brew install xcodegen
cd 7_ios_app
xcodegen generate
open OBD2Logger.xcodeproj
```

In Xcode unter *Signing & Capabilities* dein Team wählen. Falls Xcode meckert, die Bundle-ID
`de.obd2logger.app` in etwas Eigenes ändern. Dann das iPhone als Ziel wählen und starten.

Ohne XcodeGen geht es auch von Hand: in Xcode ein neues iOS-App-Projekt „OBD2Logger“ (SwiftUI) anlegen, die
erzeugte `ContentView.swift` und die App-Datei löschen, den Ordner `OBD2Logger/` hineinziehen und unter
*Info* den Schlüssel `NSBluetoothAlwaysUsageDescription` mit einem Satz eintragen.

Prüfen ohne Mac (Windows/Linux mit Swift): `sh pc_check/typecheck.sh`.

## Erstes Verbinden

1. Logger einstecken. Ab jetzt sind **5 Minuten Zeit zum Koppeln**. Ist das Auto aus, wartet der Logger
   2 Minuten auf die App, bevor er schläft. Im Tischmodus (nur USB) geht Koppeln immer.
2. App öffnen. Der Logger erscheint in der Liste, antippen.
3. iOS fragt nach der PIN: `ble_pin` aus der `CONFIG.TXT`, voreingestellt **123456**. Die PIN sollte in der
   App unter *Einstellungen → Bluetooth* geändert werden.

Danach verbindet sich das iPhone immer wieder von selbst, ohne PIN. Ein anderes iPhone kann nur nach erneutem
Einstecken des Loggers dazukommen.

**Kopplung kaputt** (Logger neu geflasht, Meldung „Kopplung fehlgeschlagen“): in den iOS-Einstellungen unter
Bluetooth den Logger antippen, „Dieses Gerät ignorieren“, Logger neu einstecken, neu koppeln.

## Firmware-Update

`3_firmware/build-logger/obd2logger.bin` aufs iPhone bringen (AirDrop, iCloud Drive, Dateien-App). Dann
*Logger → Update einspielen …* und die Datei wählen. Etwa 1,6 MB dauern je nach iPhone 1 bis 2 Minuten.
Danach „Neu starten mit der neuen Version“. Startet die neue Firmware nicht sauber, nimmt der Logger
von selbst wieder die alte.

Das erste Mal muss die Firmware mit dem neuen Speicherlayout (zwei App-Bereiche) **per USB** geflasht
werden. Ab dann geht es per Bluetooth.

## Dateien

| Datei | Inhalt |
|---|---|
| `OBD2Logger/Link/LoggerLink.swift` | die Verbindung: Suchen, Koppeln, Wiederverbinden, Befehle, Update |
| `OBD2Logger/Model/LoggerProtocol.swift` | Zeilen zusammensetzen, Meldungen lesen, Eingaben prüfen, Update-Fenster |
| `OBD2Logger/Model/Signals.swift` | **generiert** aus jolts `meb.js`: `node ../3_firmware/tools/gen_signals_swift.js <jolt>/frontend/platforms/meb.js > OBD2Logger/Model/Signals.swift` |
| `OBD2Logger/Model/ConfigCatalog.swift` | deutsche Beschriftung der Einstellungen |
| `OBD2Logger/Views/` | die fünf Reiter |
| `OBD2LoggerTests/` | XCTest für den Protokollteil (in Xcode: Cmd-U) |
| `pc_check/` | dieselben Prüfungen ohne Xcode, dazu die Typprüfung der Verbindung |
