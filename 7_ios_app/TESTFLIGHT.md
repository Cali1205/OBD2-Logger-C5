# App über GitHub bauen und per TestFlight aufs iPhone

Gebaut wird auf einem Mac von GitHub (`.github/workflows/ios.yml`). Es gibt zwei Stufen:

- **Bei jedem Push** in `7_ios_app/` baut GitHub die App für den Simulator und führt die Protokolltests aus. Dafür
  braucht es kein Apple-Konto. So zeigen sich Fehler beim Übersetzen, bevor irgendetwas signiert wird.
- **Auf Knopfdruck** (Actions → „iOS app“ → *Run workflow* → Haken bei *Sign and upload to TestFlight*) signiert
  GitHub die App und lädt sie zu App Store Connect hoch. Nach 10 bis 30 Minuten Verarbeitung steht sie in TestFlight.

Signiert wird mit Xcodes automatischer Signierung über einen API-Schlüssel. Zertifikate und Profile musst du nicht
von Hand anlegen oder exportieren.

## Einmal einrichten

1. **Apple Developer Program.** TestFlight braucht die bezahlte Mitgliedschaft (99 € im Jahr). In App Store Connect
   unter *Geschäftlich* müssen die aktuellen Vereinbarungen akzeptiert sein, sonst lehnt der Upload ab.

2. **Bundle-ID registrieren.** [developer.apple.com](https://developer.apple.com/account/resources/identifiers/list)
   → *Identifiers* → **+** → *App IDs* → *App* → *Explicit*: `de.obd2logger.app`. Zusätzliche Capabilities braucht
   die App nicht, Bluetooth ist keine. Wenn du eine eigene ID nimmst, zum Beispiel `de.deinname.obd2logger`, trag sie
   in GitHub als Variable `BUNDLE_ID` ein (Schritt 6).

3. **App in App Store Connect anlegen.** [appstoreconnect.apple.com](https://appstoreconnect.apple.com) → *Apps* →
   **+** → *Neue App*: Plattform iOS, ein Name, Sprache Deutsch, die Bundle-ID aus Schritt 2, als SKU irgendetwas
   wie `obd2logger`. Der Name muss im ganzen App Store eindeutig sein, auch wenn die App nie veröffentlicht wird.
   Ist „OBD2 Logger“ vergeben, nimm etwas wie „OBD2 Logger RS“. Der Name auf dem Home-Bildschirm bleibt trotzdem
   „OBD2 Logger“.

4. **API-Schlüssel erzeugen.** App Store Connect → *Benutzer und Zugriff* → *Integrationen* → *App Store Connect
   API* → *Team-Schlüssel* → **+**. Als Zugriff **Admin** wählen: Nur damit darf Xcode das Verteilungszertifikat
   selbst anlegen. Die `.p8`-Datei lässt sich **nur einmal** herunterladen. Notiere die *Schlüssel-ID* und oben auf
   der Seite die *Issuer-ID*.

5. **Team-ID.** [developer.apple.com/account](https://developer.apple.com/account) → *Mitgliedschaft*: die
   zehnstellige Team-ID.

6. **In GitHub eintragen.** Im Repository → *Settings* → *Secrets and variables* → *Actions*:

   | Secret | Inhalt |
   |---|---|
   | `APPLE_TEAM_ID` | Team-ID aus Schritt 5 |
   | `ASC_KEY_ID` | Schlüssel-ID aus Schritt 4 |
   | `ASC_ISSUER_ID` | Issuer-ID aus Schritt 4 |
   | `ASC_KEY_P8` | der ganze Inhalt der `.p8`-Datei, mit den Zeilen `-----BEGIN PRIVATE KEY-----` und `-----END …` |

   Nur bei eigener Bundle-ID zusätzlich unter *Variables*: `BUNDLE_ID`.

   Die `.p8`-Datei gehört nie ins Repository, `.gitignore` schließt sie aus.

7. **Erster Upload.** Actions → „iOS app“ → *Run workflow* → Haken setzen → *Run*. Läuft er durch, erscheint der
   Build in App Store Connect unter *TestFlight*. Dort unter *Interne Tests* eine Gruppe anlegen und dich selbst
   eintragen. Auf dem iPhone die App **TestFlight** installieren und die Einladung annehmen.

## Danach

- Die Build-Nummer ist die Laufnummer des Workflows, sie steigt von selbst. Für eine neue sichtbare Version
  `MARKETING_VERSION` in `project.yml` erhöhen.
- TestFlight-Builds laufen 90 Tage. Danach einfach neu hochladen.
- Läuft der Test-Job rot, stehen die Fehlermeldungen von Xcode im Log des Schritts „Build and test on a simulator“.

## Wenn es klemmt

| Meldung | Ursache |
|---|---|
| `secret for … is missing` | Schritt 6 unvollständig |
| `No Accounts` / `No signing certificate` | Schlüssel nicht mit Rolle Admin erzeugt (Schritt 4) |
| `No profiles for 'de.obd2logger.app'` | Bundle-ID nicht registriert, oder sie weicht von `BUNDLE_ID` ab (Schritt 2) |
| Upload: `Invalid Bundle` / Agreement | Vereinbarungen in App Store Connect nicht akzeptiert (Schritt 1) |
| `Unable to find a destination` / unbekanntes `runs-on` | GitHub hat die Runner-Bezeichnung geändert: in `ios.yml` `macos-26` durch die aktuelle ersetzen. App Store Connect verlangt ein aktuelles iOS-SDK, also ein aktuelles Xcode. |
