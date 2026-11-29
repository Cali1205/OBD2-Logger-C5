# Gehäuse drucken (v1-Basisplatine, 40 × 40 mm)

| Datei | Inhalt |
|---|---|
| `obd2logger_case_druckplatte.3mf` | beide Halbschalen nebeneinander, fertig ausgerichtet – in Bambu Studio öffnen |
| `case_lower.stl`, `case_upper.stl` | dieselben Teile einzeln |
| `obd2logger_case.scad` | parametrische Quelle (OpenSCAD) |

Die Teile liegen bereits mit der offenen Seite nach oben auf dem Druckbett; nicht drehen.
Außenmaß zusammengebaut etwa 45 × 56 × 22 mm.

## Einstellungen (Vorschlag)

- Material **PETG** (oder ASA/ABS). PLA wird im Sommer im Auto weich.
- Düse 0,4 mm, Schichthöhe 0,2 mm, 3 Wandlinien, 15–20 % Füllung.
- Stützen: voraussichtlich nicht nötig (nur kurze Brücken über USB- und Kartenöffnung) – in der Vorschau des Slicers prüfen.
- Zusammenbau: 2 Schrauben M2,5 × 10 (Kunststoff-/Blechschraube), optional Kabelbinder 2,5 mm in der Nut am Stecker.

## Vor dem Drucken: Stecker nachmessen

Die Maße des OBD-Steckers sind **Schätzwerte**. Miss deinen Stecker und trage die Werte oben in der
`.scad`-Datei ein (`rb_w`, `rb_h`, `rb_len`, `mp_w`, `mp_h`), dann neu exportieren:

```
openscad -D 'part="lower"' -o case_lower.stl obd2logger_case.scad
openscad -D 'part="upper"' -o case_upper.stl obd2logger_case.scad
openscad -D 'part="plate"' -o obd2logger_case_druckplatte.3mf obd2logger_case.scad
```

Schick mir die Maße, dann erzeuge ich die Dateien neu.

Das Gehäuse passt zur **v1-Platine**. Der Steckbrett-Prototyp passt nicht hinein; das Gehäuse der v2
liegt unter `5_v2_eingefroren/enclosure/`.
