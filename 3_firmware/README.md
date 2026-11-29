# OBD2-Logger C5 – Firmware (ESP-IDF)

Liest einen VW-MEB (ID. Buzz) über die OBD-Buchse aus, puffert auf microSD und lädt nach InfluxDB 3 hoch,
sobald ein bekanntes WLAN (Heimnetz oder Handy-Hotspot) in Reichweite ist.

Dazu eine iOS-App per Bluetooth: aktuelle Werte, Konfiguration, Firmware-Update (`../7_ios_app/`).

**Stand:** Alle Varianten bauen mit ESP-IDF v5.5.6 ohne Warnung, die PC-Tests laufen. Logger, Bluetooth und App
sind **noch nicht am Fahrzeug und noch nicht mit einem iPhone getestet**. Was geprüft ist und was nicht, steht
unter „Prüfstand“.

## Aufbau

```
components/core/        hardwareunabhängig, auf dem PC getestet
  core.c                ISO-TP, UDS-Prüfung, Dekodierung, Zeitzuordnung, Fahrten/Ladevorgänge, Konfiguration
  profile_meb.c         GENERIERT aus jolt/frontend/platforms/meb.js (90 Abfragen, 7 Steuergeräte, mit GPS)
main/
  app_main.c            Ablauf: schlafen – Spannung prüfen – abfragen – ruhen lassen
  can_bus.c             Anfrage/Antwort (ISO-TP-Ablauf, Wartezeiten)
  can_twai.c            CAN über den eingebauten TWAI-Controller (Platine oder Transceiver-Board)
  can_mcp2515.c         CAN über ein MCP2515-Modul am SPI-Bus (Steckbrett; Auswahl: sdkconfig.mcp2515)
  storage.c             microSD: Versorgung schalten, Logdateien, Upload-Zeiger
  net.c                 WLAN, HTTP-Upload, Zeitbezug
  power.c, led.c        Spannungsmessung, Tiefschlaf, Status-LED
  ble.c                 Bluetooth LE für die App: Werte, Zustand, Konfiguration (Protokoll: ../7_ios_app/PROTOKOLL.md)
  ota.c                 Firmware-Update über Bluetooth, mit Rückfall auf die alte Version
  sniff.c, sniff.html   Sniffer-Variante: nur mithören (Y-Kabel), eigenes WLAN mit Bedienseite
partitions.csv          4 MB: zwei App-Bereiche à 1,9 MB (Update), NVS
tools/gen_profile.js    jolt-Profil → C
tools/gen_signals_swift.js  jolt-Profil → Namen/Einheiten für die App
test/host/              PC-Tests gegen jolts Decoder-Baseline
CONFIG.TXT.example      Einstellungen für die SD-Karte
```

Das Fahrzeugprofil ist **dein `meb.js` aus jolt, unverändert übernommen**: gleiche Feldnamen, gleiche
Rechenreihenfolge, gleiche Signalnamen (`soc_raw`, `voltage_v`, `current_a`, `odometer_km` …). jolt bleibt die
Referenz. Nach einer Änderung dort:

```
node tools/gen_profile.js <jolt>/frontend/platforms/meb.js > components/core/profile_meb.c
```

Abweichung von meiner Ankündigung: Das Profil ist einkompiliert und liegt nicht als Datei auf der SD-Karte.
So gibt es genau eine Quelle (jolt), und der Generator bricht bei einem fehlerhaften Profil ab, statt dass der
Logger im Auto still nichts liest.

## Bauen und flashen

ESP-IDF **v5.5 oder neuer** (gebaut mit v5.5.6).

```
idf.py -B build-logger -D SDKCONFIG=build-logger/sdkconfig set-target esp32c5 build
idf.py -B build-logger -p <port> flash monitor        # USB-C des Zero, kein Adapter nötig
```

**Einmal per USB flashen.** Diese Version hat ein neues Speicherlayout (`partitions.csv`: zwei App-Bereiche
für Updates). `flash` schreibt Bootloader, Partitionstabelle und App neu. Die Einstellungen liegen auf der Karte
und bleiben. Ab dann gehen Updates auch per Bluetooth aus der App.

`sdkconfig.defaults` stellt 4 MB Flash ein – bei mehr Flash in `menuconfig` anpassen.

## Sniffer (OBDeleven & Co. mithören)

Eigene Firmware-Variante, um die Kommunikation eines anderen Diagnosegeräts (z. B. OBDeleven) über ein
OBD-Y-Kabel mitzuschneiden. Der CAN-Controller läuft **nur hörend**: kein ACK, kein Fehlerrahmen, keine
eigene Anfrage. Der Logger kann den Bus also weder stören noch das Auto wecken. Einzige Ausnahme ist der
Knopf **„Auto abfragen“**: Er fragt einmal den Ladestand beim BMS ab (`22 02 8C`, wie der Logger) und die
GPS-Position des Autos bei der OCU (`17FC00BA`, `22 24 30`, aus jolts `meb.js`) und hört danach sofort wieder
nur zu. Das Ergebnis steht auf dem Knopf und als Notiz im Ablauf. „Anfrage ohne
Bestätigung“ heißt: Niemand hat den Rahmen quittiert, also Verdrahtung, CAN-H/L oder Bus prüfen.

```
idf.py -B build-sniff -D SDKCONFIG=build-sniff/sdkconfig -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.sniff" set-target esp32c5 build
idf.py -B build-sniff -p <port> flash
```

Mit MCP2515 auf dem Steckbrett: `sdkconfig.defaults;sdkconfig.mcp2515;sdkconfig.sniff`. Verdrahtung und Gehäuse dafür: `../6_sniffer/`.

**Bedienung:** Mit dem Handy ins WLAN `OBD2-Sniff` (Passwort `obd2sniff`), dann `http://192.168.4.1` öffnen.
Das OBDeleven steuerst du dabei mit einem zweiten Gerät, oder du wechselst zwischen den Apps.

- **Ablauf** zeigt Anfrage und Antwort als eine Zeile, schon zusammengesetzt (ISO-TP) und benannt
  (`ReadDID F190`, `WriteDID 0600`, `NRC 31 requestOutOfRange`). Schreib- und Steuerdienste (2E, 2F, 31, 27,
  Session ≠ default …) sind orange hinterlegt. TesterPresent ist standardmäßig ausgeblendet.
- **Notiz** oder **Marke**, *bevor* du in der App etwas antippst („jetzt Tagfahrlicht aus“). Die Notiz
  landet mit Zeitstempel im Ablauf und auf der Karte. Tippe auf eine Zeile, dann wird sie als Bezug in die
  Notiz übernommen.
- **DIDs** listet jeden gelesenen oder geschriebenen Datenwert pro Steuergerät mit dem letzten Wert.
  Ändert sich ein Wert, blinkt die Zeile und bleibt gelb. Das ist der schnellste Weg zu „welcher DID ist
  dieser Schalter“: den Schalter umlegen, OBDeleven neu lesen lassen, gelbe Zeile ansehen.
- Steuergeräte und DIDs per Antippen benennen. Die Namen bleiben im Browser, „Namen sichern“ exportiert sie
  als JSON, „Dateien öffnen“ liest sie wieder ein.
- **Transkript** lädt den Ablauf mit Notizen als Text herunter.
- **Aufnahme speichern** lädt alles live Empfangene (Rahmen und Notizen) als eine Datei herunter. Ohne
  Karte ist das die Aufzeichnung; „Dateien öffnen“ liest sie wieder ein.

**Karte:** Pro Start entstehen `SNIFF/Snnnnn.LOG` (alle Rahmen im candump-Format, lesbar mit SavvyCAN,
python-can und can-utils) und `SNIFF/Snnnnn.TXT` (Notizen, gleiche Zeitbasis). Unter **Dateien** lassen sie
sich direkt übers WLAN herunterladen. Dieselbe Seite (`main/sniff.html`) am PC im Browser öffnen und beide
Dateien über „Dateien öffnen“ laden, dann zeigt sie die Aufnahme genauso wie live. Zeiten sind Sekunden seit
dem Einschalten; die Uhrzeit des Handys wird beim Verbinden als `#clock`-Notiz mitgeschrieben.

**Grenzen:** Live hält die Seite die letzten 2048 Rahmen. Wer langsamer abholt, sieht „live verpasst“,
die Karte hat trotzdem alles. Die Paarung Anfrage↔Antwort wird gelernt (VW 11-Bit wie 710/77A folgt keiner
festen Regel); bei mehreren gleichzeitig offenen Anfragen desselben Dienstes kann die erste Zuordnung falsch
sein und korrigiert sich bei der nächsten. Der Sniffer schläft nicht: Y-Kabel nach der Sitzung abziehen.
Der Decoder wird mit `node test/host/sniff_test.cjs` geprüft.

## Einrichten

1. microSD mit FAT32 formatieren, `CONFIG.TXT.example` als `CONFIG.TXT` ins Hauptverzeichnis, ausfüllen.
2. In InfluxDB 3 eine Datenbank anlegen und ein Token mit Schreibrecht erzeugen. Die Tabellen entstehen beim
   ersten Schreiben von selbst.
3. **Tischtest ohne Auto:** nur USB anstecken. Ohne 12 V an Pin 16 läuft der Logger im Tischmodus: Er liest die
   Konfiguration, verbindet sich mit dem WLAN, versucht einen Upload und meldet alle 5 s die Spannung.
   Der CAN-Transceiver der Platine hat dabei keine Versorgung – gelesen wird nichts.
4. Im Auto: einstecken, Zündung an. Grün blitzt bei jeder Abfragerunde, Blau beim Einschlafen, dreimal Rot beim Start = keine Karte.

**Minimalaufbau (nur ESP32-C5-Zero + Transceiver-Board an GP4/GP5, Strom vom USB).** Dieselbe Firmware, dieselbe App:
- Ohne Spannungsteiler an GP1 misst der Logger 0 V (ein offener Pin wird über den internen Pull-down erkannt).
- Der Transceiver hat Strom vom 3V3-Pin. Der Logger erkennt ihn am Ruhepegel von RXD und fragt alle 30 s, ob ein
  Auto antwortet. Antwortet es, läuft er wie im Auto (Zustand `usb` in der App), schläft aber nie ein. Antwortet
  es drei Runden nicht mehr, wartet er wieder.
- Ohne microSD wird nichts gespeichert und nichts hochgeladen. Live-Werte, Fahrten und Laden in der App sowie die
  Live-Meldung an jolt gehen trotzdem. Die Einstellungen speichert die App dann im Flash des ESP (NVS); steckt
  später eine Karte, gilt wieder deren `CONFIG.TXT`.
- Koppeln ist ohne 12 V immer offen.
- Nicht im Auto stecken lassen: Ohne Spannungsmessung fragt er immer wieder und hält den Bus wach.

## Ablauf

- **Schlaf:** Alle `sleep_check_s` (20 s) wacht der Chip kurz auf und misst die Spannung an Pin 16 – ohne den
  CAN-Bus anzufassen, denn jede Anfrage weckt das Auto (dieselbe Überlegung wie `ATRV` in jolt).
- **Wach:** Liegt die Spannung über `v_awake` (13,0 V, DC/DC läuft = Auto an oder lädt), fragt er alle
  `interval_s` (5 s) die fälligen Werte ab. Zuerst den Ladestand: bleibt der aus, wird die Runde abgebrochen.
  Eine Abfrage, die dreimal nicht antwortet, fällt bis zum nächsten Start weg (wie in jolt).
- **Ruhen lassen:** Ohne Fahrt und ohne Laden seit `quiet_after_s` (5 min) stellt er die Abfragen für
  `quiet_len_s` (3 min) ein. Fällt die Spannung dann ab, war das Auto nur seinetwegen wach → schlafen.
  Bleibt sie oben, macht er weiter. **In diesen 3 Minuten wird nichts aufgezeichnet.**
- **Upload:** Ein eigener Task sucht alle `upload_every_s` nach einem bekannten Netz und lädt geschlossene
  Dateien hoch. Vor dem Einschlafen gibt es einen letzten Versuch (Ankunft zu Hause), geparkt mit Restdaten
  alle `pending_retry_s` (15 min).

### Zeit

Der Logger hat keine Echtzeituhr und im Auto meist kein Netz. Jede Zeile bekommt deshalb die **Geräteuhr**
(läuft im Tiefschlaf weiter, beginnt nach Stromausfall bei 0). Bei jedem Kontakt zum Server liest er dessen
`Date`-Kopfzeile und merkt sich das Paar Geräteuhr ↔ UTC in `SYNC.CSV`. Beim Upload wird zwischen zwei solchen
Punkten linear umgerechnet, das gleicht die Drift des internen Oszillators aus. Genauigkeit: etwa ±1 s an den
Stützpunkten. Daten aus einer Stromphase ganz ohne Serverkontakt lassen sich nicht datieren und werden als
`.ORP` beiseitegelegt.

## App und Bluetooth

Der Logger meldet sich per Bluetooth LE als `ble_name` (Voreinstellung `OBD2-Logger`), solange er wach ist:
bei laufendem Auto, beim Laden, im Tischmodus und 2 Minuten nach dem Einstecken. Ist eine App verbunden, schläft
er nicht ein (höchstens 10 Minuten nach dem Abstellen). Die LED blinkt dann alle 2 s türkis.

- **Werte:** Nach jeder Abfragerunde geht dieselbe Zeile an die App, die auf die Karte kommt, dazu Fahrten
  und Ladevorgänge, sobald sie abgeschlossen sind.
- **Konfiguration:** Die App liest alle Schlüssel mit Typ und Bereich, ändert einzelne Werte und lässt den
  Logger `CONFIG.TXT` neu schreiben: Kommentare und Reihenfolge bleiben, die alte Fassung liegt als
  `CONFIG.BAK` daneben. Wirksam nach Neustart. Passwörter und Token verlassen den Logger nie.
- **Sicherheit:** Befehle nur über eine verschlüsselte, mit PIN gekoppelte Verbindung (LE Secure Connections).
  Neue iPhones koppeln nur in den ersten 5 Minuten nach dem Einstecken und im Tischmodus. **Die
  Voreinstellung `ble_pin=123456` ändern.**
- **Update:** Die App schickt `build-logger/obd2logger.bin`. Der Logger prüft Länge, SHA-256 und dass es eine
  Logger-Firmware ist, schreibt in den freien App-Bereich und startet nach dem Neustart daraus. Kommt die neue
  Version nicht bis `app_main`, startet der Bootloader wieder die alte.

`ble=0` in `CONFIG.TXT` schaltet Bluetooth ganz ab.

## Live-Meldung an jolt

Mit `jolt_url` und `jolt_token` (das Logger-Token des Fahrzeugs aus jolt) schickt der Logger alle `jolt_every_s`
(15 s) den neuesten Punkt an `POST /api/live/report`: Position aus dem GPS des Autos, Ladestand, Tempo,
Außentemperatur, lädt ja/nein. Das geschieht nur, solange ohnehin ein WLAN verbunden ist (Hotspot des Handys
im Auto); für jolt sucht der Logger kein Netz. Ohne GPS-Fix oder Ladestand geht nichts raus, weil jolt beides
verlangt. Läuft in jolt gerade keine Fahrt, antwortet jolt mit „nicht aufgenommen“, das ist kein Fehler.
Lehnt jolt das Token ab (401), hört der Logger bis zum nächsten Start auf, damit jolt ihn nicht sperrt. Die
App zeigt unter *Logger*, wann die letzte Meldung angekommen ist.

## Daten in InfluxDB 3

Alle Tabellen tragen das Tag `vehicle`.

| Tabelle | Zeitstempel | Felder |
|---|---|---|
| `signals` | Messzeitpunkt | alle Werte aus dem Profil unter ihren jolt-Namen, dazu `soc_bms_pct`, `soc_pct` (Anzeige-Ladestand, `bms·51/46−6,4`), `power_kw`, `vbat_v`. GPS des Autos als `gps_lat`/`gps_lon` (6 Nachkommastellen) |
| `trips` | Fahrtbeginn | `duration_s`, `soc_start`, `soc_end`, `odo_start`, `odo_end`, `distance_km`, `energy_kwh` (netto aus den Energiezählern), `recup_kwh`, `kwh_per_100km`, `speed_max_kmh`, `outside_temp_c`, mit GPS `lat_start`, `lon_start`, `lat_end`, `lon_end` |
| `charges` | Ladebeginn | `duration_s`, `soc_start`, `soc_end`, `energy_kwh` (in den Akku, aus dem Ladezähler), `power_max_kw`, `power_avg_kw`, `dc` (1 bei > 12,5 kW), `outside_temp_c`, mit GPS `lat`, `lon` (Ladeort) |

**GPS** kommt aus dem Auto selbst: Telematik-Steuergerät (OCU, `17FC00BA`), `22 24 30`, zwei Texte wie
`48°46'33.6"N`. Abfrage und Umrechnung sind aus jolts aktuellem `meb.js` übernommen. Ein Ausfall stört nichts:
Antwortet die OCU dreimal nicht, fällt die Abfrage bis zum nächsten Start weg.

```sql
-- Letzte Fahrten
SELECT time, distance_km, energy_kwh, kwh_per_100km, soc_start, soc_end FROM trips ORDER BY time DESC LIMIT 20;
-- Ladekurve eines Ladevorgangs
SELECT time, soc_pct, power_kw FROM signals
WHERE time BETWEEN '2026-11-12T08:00:00Z' AND '2026-11-12T09:00:00Z' ORDER BY time;
```

Eine Fahrt endet nach `trip_gap_s` Stillstand, beim Ladebeginn oder wenn das Auto einschläft. Ein Ladevorgang
beginnt, wenn im Stand zwei Runden lang mehr als 1 A in den Akku fließt, und endet nach 2 min ohne Ladestrom.

## Prüfstand

**Geprüft**

- Dekodierung, ISO-TP-Zusammenbau und UDS-Quittung gegen jolts `tools/fixtures/meb_platform_baseline.json`:
  534 Antworten (445 davon mehrteilig), alle Werte identisch mit jolts Decoder. Dazu die am Auto bestätigte
  Antwort `04 62 02 8C B4` → 72,0 % brutto / 73,4 % Anzeige.
- Zeitzuordnung, `Date`-Parser, Line-Protocol-Ausgabe, Fahrt-/Ladeerkennung mit Start, Ziel und Ladeort an
  einem durchgespielten Ablauf (Fahrt → Ampel → Laden → Parken). `make -C test/host JOLT=<pfad zu jolt>`
- GPS-Dekodierung wie jolts `gpsDms`: Nord/Süd/Ost/West, kein Fix (leer oder 0/0), Minuten ≥ 60.
- Konfiguration: Bereichsprüfung, zu lange Werte, Steuerzeichen, Geheimnisse geschwärzt, und `CONFIG.TXT`
  neu schreiben mit Kommentaren, doppelten Schlüsseln und Rücklesen aller Felder.
- Build aller Varianten (Logger, Sniffer TWAI/MCP2515, CAN-Test) mit ESP-IDF v5.5.6, ohne Warnung.
- App-Protokoll (Zeilen über mehrere Notifications, alle Meldungen, Eingabeprüfung, Update-Fenster) mit der
  Swift-Toolchain auf dem PC: `sh ../7_ios_app/pc_check/typecheck.sh`.

**Nicht geprüft – beim ersten Bauen und Fahren hinschauen**

1. **Bluetooth am Gerät.** Werbung, Kopplung mit PIN, Notifications mit iOS-MTU, Konfigurieren, Update.
   Zum ersten Test reicht der Tischmodus (nur USB): Koppeln ist dort immer offen.
2. **GPS am Auto.** Ob die OCU des ID. Buzz auf `22 24 30` antwortet, ist in jolt bestätigt, hier nicht.
3. **Stromrichtung.** Die Ladeerkennung nimmt an: `current_a` > 0 = Laden (jolts MEB-Doku: negativ = Entladen).
   Ist es am Auto umgekehrt, entstehen keine Ladevorgänge. Am ersten Ladevorgang in `signals` prüfen;
   die Schwelle steht in `core.c` (`CHARGE_A`).
4. **CAN-Details am Fahrzeug.** Füllbyte `0x55` (einstellbar), Flusskontrolle `30 00 00`, 300 ms Antwortzeit.
   Dein ELM-Dongle hat das bisher verdeckt. Die 11-Bit-Steuergeräte (Klima, `AKKU11`, Ladegerät) sind schon in
   jolt als unbestätigt markiert.
5. **Weck- und Schlafverhalten.** `v_awake` und die Ruhezeiten sind Annahmen. Wenn das Auto mit eingestecktem
   Logger nicht einschläft: `quiet_after_s` senken, `quiet_len_s` erhöhen. 12-V-Batterie in den ersten Tagen
   beobachten.
6. **SD-Upload-Pfad** (Dateien, Zeiger, Rotation) und das Neuschreiben von `CONFIG.TXT` auf der Karte laufen
   nur auf dem Gerät und sind ungetestet.
7. **Strenger beim Einlesen.** Ein Wert außerhalb seines Bereichs (z. B. `interval_s=0`) wurde früher auf die
   Grenze gesetzt, jetzt bleibt die Voreinstellung und das Log meldet die Zeile.

## Bewusst nicht enthalten

- Keine Roh-CAN-Aufzeichnung. An der OBD-Buchse des MEB liegt ohnehin kein Mitlese-Verkehr an.
- Antwortet InfluxDB mit 400 (Teil eines Pakets abgelehnt, z. B. Typkonflikt), wird das Paket nicht wiederholt.
  Mit `keep_files=1` bleiben die Dateien als `.DON` auf der Karte.
- Endet die Versorgung mitten in einer Fahrt, fehlt deren Zeile in `trips`; die `signals` sind vorhanden.
