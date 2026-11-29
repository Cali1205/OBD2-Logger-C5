/* How the CONFIG.TXT keys are shown. Keys the firmware sends but this table does not know still appear,
 * under "Weitere", with their raw name. */
import Foundation

struct ConfigLabel {
    let section: String
    let title: String
    let help: String
    var unit: String = ""
    var toggle = false
}

enum ConfigCatalog {
    static let sections = ["WLAN", "InfluxDB", "jolt", "Fahrzeug", "Abfragen", "Upload", "Bluetooth", "Weitere"]

    static let labels: [String: ConfigLabel] = {
        var l: [String: ConfigLabel] = [:]
        for i in 1...4 {
            l["wifi\(i)_ssid"] = ConfigLabel(section: "WLAN", title: "Netz \(i)", help: "Name (SSID). Verbunden wird mit dem stärksten bekannten Netz.")
            l["wifi\(i)_pass"] = ConfigLabel(section: "WLAN", title: "Passwort \(i)", help: "")
        }
        l["influx_url"] = ConfigLabel(section: "InfluxDB", title: "Server", help: "Basis-URL ohne Pfad, z. B. https://influx.example.org")
        l["influx_db"] = ConfigLabel(section: "InfluxDB", title: "Datenbank", help: "")
        l["influx_token"] = ConfigLabel(section: "InfluxDB", title: "Token", help: "Mit Schreibrecht auf diese Datenbank")
        l["vehicle"] = ConfigLabel(section: "Fahrzeug", title: "Fahrzeug-Tag", help: "Wert des Tags vehicle in allen Tabellen")
        l["can_pad"] = ConfigLabel(section: "Fahrzeug", title: "Füllbyte", help: "Füllbyte der Anfragen, VW-Tester: 0x55")
        l["interval_s"] = ConfigLabel(section: "Abfragen", title: "Abfrage alle", help: "Sekunden zwischen zwei Runden", unit: "s")
        l["v_awake"] = ConfigLabel(section: "Abfragen", title: "Wach ab", help: "Spannung an Pin 16, ab der das Auto als an oder ladend gilt", unit: "V")
        l["quiet_after_s"] = ConfigLabel(section: "Abfragen", title: "Ruhe nach", help: "So lange ohne Fahrt und ohne Laden: Abfragen einstellen", unit: "s")
        l["quiet_len_s"] = ConfigLabel(section: "Abfragen", title: "Ruhedauer", help: "So lange bleibt der Bus in Ruhe, bevor die Spannung entscheidet", unit: "s")
        l["sleep_check_s"] = ConfigLabel(section: "Abfragen", title: "Schlaf-Prüfung alle", help: "Tiefschlaf zwischen zwei Spannungsmessungen", unit: "s")
        l["trip_gap_s"] = ConfigLabel(section: "Abfragen", title: "Fahrtende nach", help: "Stillstand, der eine Fahrt beendet", unit: "s")
        l["upload_every_s"] = ConfigLabel(section: "Upload", title: "WLAN suchen alle", help: "Während das Auto an ist", unit: "s")
        l["pending_retry_s"] = ConfigLabel(section: "Upload", title: "Geparkt erneut alle", help: "Upload-Versuch, wenn noch Dateien auf der Karte liegen", unit: "s")
        l["keep_files"] = ConfigLabel(section: "Upload", title: "Dateien behalten", help: "Hochgeladene Dateien als .DON auf der Karte lassen", toggle: true)
        l["ble"] = ConfigLabel(section: "Bluetooth", title: "Bluetooth", help: "Aus: Die App kann den Logger erst wieder nach Ändern der CONFIG.TXT erreichen.", toggle: true)
        l["ble_name"] = ConfigLabel(section: "Bluetooth", title: "Name", help: "So erscheint der Logger in der App")
        l["ble_pin"] = ConfigLabel(section: "Bluetooth", title: "PIN", help: "Sechsstellig, fragt das iPhone beim Koppeln ab. Gilt für neue Kopplungen.")
        l["jolt_url"] = ConfigLabel(section: "jolt", title: "Server", help: "Für die Live-Ansicht in jolt, z. B. https://jolt.example.org. Leer = aus.")
        l["jolt_token"] = ConfigLabel(section: "jolt", title: "Logger-Token", help: "In jolt beim Fahrzeug unter „Logger-Token“ erzeugen")
        l["jolt_every_s"] = ConfigLabel(section: "jolt", title: "Melden alle", help: "Nur wenn ein WLAN da ist, etwa der Hotspot dieses iPhones", unit: "s")
        return l
    }()

    static func label(_ key: String) -> ConfigLabel {
        labels[key] ?? ConfigLabel(section: "Weitere", title: key, help: "")
    }
}
