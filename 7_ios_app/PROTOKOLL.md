# Bluetooth-Protokoll Logger ↔ App

Gilt für die Firmware ab dieser Version (`3_firmware/main/ble.c`, `ota.c`) und die App in diesem Ordner.
Aufgebaut wie der Nordic-UART-Dienst: Textzeilen in beide Richtungen. Darum lässt sich der Logger auch ohne die
App mit einer generischen BLE-App wie nRF Connect oder LightBlue bedienen, zum Beispiel zur Fehlersuche.

## Dienst

| UUID | Rolle | Eigenschaften |
|---|---|---|
| `0BD20001-C5A1-4E2B-9F6D-3A7C1E0B5D01` | Dienst, steht in der Werbung | |
| `0BD20002-…` (RX) | Befehle an den Logger | Write, Write without response, verschlüsselt + authentisiert |
| `0BD20003-…` (TX) | Meldungen vom Logger | Notify; Read (liefert den Zustand und löst die Kopplung aus) |
| `0BD20004-…` (OTA) | Firmware-Bytes | Write without response, verschlüsselt + authentisiert |

Name in der Werbung: `ble_name` aus `CONFIG.TXT` (Voreinstellung `OBD2-Logger`).

**Kopplung.** LE Secure Connections mit Passkey. Der Logger hat kein Display und gibt die PIN `ble_pin` aus
`CONFIG.TXT` vor (Voreinstellung `123456`). Das iPhone fragt beim ersten geschützten Zugriff danach. Koppeln geht
nur in den ersten **5 Minuten nach dem Einstecken** des Loggers, und im Tischmodus (nur USB) jederzeit. Ein
gekoppeltes iPhone verbindet sich danach immer. Wurde der Logger neu geflasht und die Kopplung ist weg, muss das
Gerät in den iOS-Einstellungen unter Bluetooth „ignoriert“ werden.

## Zeilen

Jede Meldung endet mit `\n` und kann sich über mehrere Notifications verteilen (MTU). Der Empfänger setzt bis
zum Zeilenende zusammen. Eine Schreiboperation an RX darf mehrere Befehle enthalten, getrennt durch `\n`.

### App → Logger

| Befehl | Antwort |
|---|---|
| `hello` | `hello <fw> <name>`, dann `status …` und die letzte `live`-Zeile |
| `status` | `status {json}` |
| `config` | je Schlüssel `meta …` und `cfg …`, am Ende `cfg-end saved\|unsaved` |
| `set <key>=<value>` | `ok set <key>` oder `err set <key> unknown key\|value not allowed` |
| `discard` | `ok discard` (vorgemerkte Änderungen verwerfen) |
| `save` | `ok save restart to apply`, `ok save nothing changed` oder `err save …` |
| `upload` | `ok upload started`, nach dem Versuch `status …` |
| `reboot` | `ok reboot`, dann trennt der Logger |
| `ota begin <bytes> <sha256>` | `ok ota ready <fenster>` oder `err ota <grund>` |
| `ota cancel` | `ok ota cancel` |

`set` ändert eine vorgemerkte Kopie, erst `save` schreibt `CONFIG.TXT` (Kommentare und Reihenfolge bleiben,
vorher wird `CONFIG.BAK` angelegt). Wirksam wird das nach `reboot`. Geheime Felder (Passwörter, Token, PIN)
kommen als `***` zurück, wenn sie gesetzt sind. Ein `set` mit `***` lässt sie unverändert.

### Logger → App

```
hello 1.2.0 OBD2-Logger
status {"state":"active","vbat":14.21,"pending":true,"wifi":"","upload_s":-1,"jolt_s":-1,"uptime_s":5321,
        "rounds":118,"fw":"1.2.0","heap":81234,"pairing":false,"vehicle":"idbuzz","card":true}
live 5321000 gps_lat=48.776,gps_lon=9.180611,soc_raw=180,voltage_v=398.5,current_a=-12.31,…,soc_pct=73.426,power_kw=-4.905,vbat_v=14.21
trip 4120000 duration_s=1200i,soc_start=80,soc_end=75,…,lat_start=48.01,lon_start=9.12,lat_end=48.24,lon_end=9.12
charge 6100000 duration_s=1800i,…,dc=1i,lat=48.24,lon=9.12
meta interval_s int 1 3600 0
cfg interval_s=5
cfg-end saved
ok set interval_s
err set interval_s value not allowed
ota at 40960
ok ota done 1.3.0
err ota checksum does not match
```

- `live`, `trip`, `charge`: Geräteuhr in ms, dann Feldliste wie in InfluxDB (Namen aus jolts `meb.js`).
  Ganzzahlen tragen ein `i` am Ende. `live` kommt nach jeder Abfragerunde, also etwa alle 5 s.
- `status.state`: `boot`, `setup` (nach dem Einstecken, Auto aus, wartet auf die App), `active` (fragt ab),
  `quiet` (lässt den Bus in Ruhe), `sleep` (schläft gleich ein), `bench` (am USB ohne 12 V, kein Auto am Bus),
  `usb` (am USB ohne 12 V, liest ein Auto über einen Transceiver mit eigener Versorgung; schläft nie).
- `status.card`: `false` ohne microSD. Dann wird nichts gespeichert, und `save` schreibt die Einstellungen in den
  Flash des Loggers (NVS) statt in `CONFIG.TXT`.
- `status.upload_s`: Sekunden seit dem letzten vollständigen Upload, `-1` = noch keiner seit dem Start.
  `status.jolt_s` genauso für die letzte Live-Meldung, die jolt angenommen hat.
- `meta <key> <str|int|real> <min> <max> <secret 0|1>`: Bei `str` ist `max` die Höchstlänge und `min 1`
  heißt „darf nicht leer sein“.

## Firmware-Update

1. App: `ota begin <bytes> <sha256 hex>` mit der `obd2logger.bin` aus `build-logger/`.
2. Logger: `ok ota ready 8192`. Die App schreibt die Datei roh an OTA, in Stücken von höchstens MTU − 3 Byte,
   und hält nie mehr als 8192 Byte über dem zuletzt gemeldeten `ota at <n>` offen.
3. Logger: `ota at <n>` alle 4 KB, am Ende `ok ota done <version>`. Danach `reboot`.
4. Das neue Image startet einmal auf Probe. Erreicht es `app_main`, bleibt es; stürzt es vorher ab, startet der
   Bootloader wieder die alte Version.

Bricht die Verbindung ab, verwirft der Logger das halbe Image. Die laufende Firmware bleibt unberührt.

**Wach bleiben.** Solange eine App verbunden ist, schläft der Logger nicht ein, höchstens 10 Minuten nach dem
Abstellen. Nach dem Einstecken wartet er zusätzlich 2 Minuten auf eine Verbindung, auch wenn das Auto aus ist.
So lässt er sich auch ohne laufendes Auto einrichten.
