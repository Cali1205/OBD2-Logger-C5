/* How the CONFIG.TXT keys are shown. Keys the firmware sends but this table does not know still appear,
 * under "Other", with their raw name. */
import Foundation

struct ConfigLabel {
    let section: String
    let title: String
    let help: String
    var unit: String = ""
    var toggle = false
}

enum ConfigCatalog {
    /// What the settings page shows itself, common things first; the rest sits under "Advanced".
    static let mainSections = ["WiFi", "Car2X", "InfluxDB", "jolt", "Bluetooth"]
    static let advancedSections = ["Polling", "Upload timing", "Car2X upload", "Vehicle", "Other"]

    static let labels: [String: ConfigLabel] = {
        var l: [String: ConfigLabel] = [:]
        for i in 1...4 {
            l["wifi\(i)_ssid"] = ConfigLabel(section: "WiFi", title: "Network \(i)", help: "Name (SSID). The logger connects to the strongest known network.")
            l["wifi\(i)_pass"] = ConfigLabel(section: "WiFi", title: "Password \(i)", help: "")
        }
        l["influx_url"] = ConfigLabel(section: "InfluxDB", title: "Server", help: "Base URL without path, e.g. https://influx.example.org")
        l["influx_db"] = ConfigLabel(section: "InfluxDB", title: "Database", help: "")
        l["influx_token"] = ConfigLabel(section: "InfluxDB", title: "Token", help: "With write access to this database")
        l["vehicle"] = ConfigLabel(section: "InfluxDB", title: "Vehicle tag", help: "Value of the vehicle tag in all tables")
        l["can_pad"] = ConfigLabel(section: "Vehicle", title: "Padding byte", help: "Padding byte of the requests, VW testers: 0x55")
        l["interval_s"] = ConfigLabel(section: "Polling", title: "Poll every", help: "Seconds between two rounds", unit: "s")
        l["v_awake"] = ConfigLabel(section: "Polling", title: "Awake above", help: "Voltage at pin 16 above which the car counts as on or charging", unit: "V")
        l["quiet_after_s"] = ConfigLabel(section: "Polling", title: "Rest after", help: "This long without driving or charging: stop polling", unit: "s")
        l["quiet_len_s"] = ConfigLabel(section: "Polling", title: "Rest duration", help: "The bus is left alone this long before the voltage decides", unit: "s")
        l["sleep_check_s"] = ConfigLabel(section: "Polling", title: "Sleep check every", help: "Deep sleep between two voltage measurements", unit: "s")
        l["trip_gap_s"] = ConfigLabel(section: "Polling", title: "Trip ends after", help: "Standstill that ends a trip", unit: "s")
        l["upload_every_s"] = ConfigLabel(section: "Upload timing", title: "Look for WiFi every", help: "While the car is on", unit: "s")
        l["pending_retry_s"] = ConfigLabel(section: "Upload timing", title: "Parked, retry every", help: "Upload attempt while files are left on the card", unit: "s")
        l["keep_files"] = ConfigLabel(section: "Upload timing", title: "Keep files", help: "Keep uploaded files on the card as .DON", toggle: true)
        l["ble"] = ConfigLabel(section: "Bluetooth", title: "Bluetooth", help: "Off: the app can only reach the logger again after CONFIG.TXT is changed.", toggle: true)
        l["ble_name"] = ConfigLabel(section: "Bluetooth", title: "Name", help: "The logger shows up in the app under this name")
        l["ble_pin"] = ConfigLabel(section: "Bluetooth", title: "PIN", help: "Six digits, the iPhone asks for it when pairing. Applies to new pairings.")
        l["jolt_url"] = ConfigLabel(section: "jolt", title: "Server", help: "For the live view in jolt, e.g. https://jolt.example.org. Empty = off.")
        l["jolt_token"] = ConfigLabel(section: "jolt", title: "Logger token", help: "Create it in jolt on the vehicle under “Logger token”")
        l["jolt_every_s"] = ConfigLabel(section: "jolt", title: "Report every", help: "Only while WiFi is available, such as this iPhone's hotspot", unit: "s")
        l["upload_fill_pct"] = ConfigLabel(section: "Car2X upload", title: "Upload on the road from", help: "With Car2X: WiFi windows at stops only once the buffer is this full (0 = at every stop). At home it always uploads.", unit: "%")
        l["upload_force_pct"] = ConfigLabel(section: "Car2X upload", title: "Upload while driving from", help: "With Car2X: from this buffer fill on, WiFi windows also while moving (every 2 min, 2.4 GHz only, e.g. phone hotspot). 0 = never.", unit: "%")
        l["car2x"] = ConfigLabel(section: "Car2X", title: "Car2X (5.9 GHz)", help: "Receive Car2X while driving (own car to InfluxDB, live map in the app). WiFi then runs only while standing. Restart to apply.", toggle: true)
        return l
    }()

    static func label(_ key: String) -> ConfigLabel {
        labels[key] ?? ConfigLabel(section: "Other", title: key, help: "")
    }
}
