/* Renders the main screens with made-up data, so that the layout can be looked at without a phone or a car.
 * Only with SCREENSHOT_DIR set (CI does, and keeps the pictures as the artifact "screens"). */
import SwiftUI
import XCTest
@testable import OBD2Logger

@MainActor
final class ScreenshotTests: XCTestCase {
    func testScreens() throws {
        guard let dir = ProcessInfo.processInfo.environment["SCREENSHOT_DIR"] else { throw XCTSkip("SCREENSHOT_DIR not set") }
        let folder = URL(fileURLWithPath: dir, isDirectory: true)
        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        let link = LoggerLink()
        feed(link.session)

        let screens: [(String, AnyView)] = [
            ("1_car", AnyView(DashboardView())),
            ("2_trips", AnyView(TripsView())),
            ("3_months", AnyView(NavigationStack { MonthsView() })),
            ("4_trip", AnyView(NavigationStack { TripDetailView(summary: link.session.summaries.last!) })),
            ("5_battery", AnyView(NavigationStack { BatteryView() })),
            ("6_values", AnyView(ValuesView())),
            ("7_logger", AnyView(DeviceView())),
            ("8_settings", AnyView(NavigationStack { ConfigView() })),
            ("9_faults", AnyView(NavigationStack { FaultCodesView() })),
            ("10_connect", AnyView(ConnectView())),
            ("11_phone_upload", AnyView(NavigationStack { PhoneUploadView() })),
        ]
        // a window without a scene stays blank
        let limit = Date().addingTimeInterval(20)
        var scene: UIWindowScene?
        while scene == nil && Date() < limit {
            RunLoop.main.run(until: Date().addingTimeInterval(0.2))
            scene = UIApplication.shared.connectedScenes.compactMap { $0 as? UIWindowScene }.first { $0.activationState != .background }
        }
        let shownIn = try XCTUnwrap(scene, "the app has no window scene")
        var pictures = Set<Data>()
        for (name, view) in screens {
            for (suffix, scheme, size) in [("", ColorScheme.light, DynamicTypeSize.large), ("_dark_large", .dark, .accessibility2)] {
                let shown = view.environment(link).environment(\.colorScheme, scheme).environment(\.dynamicTypeSize, size)
                let window = UIWindow(windowScene: shownIn)
                window.frame = CGRect(x: 0, y: 0, width: 393, height: 1100)
                window.overrideUserInterfaceStyle = scheme == .dark ? .dark : .light
                window.rootViewController = UIHostingController(rootView: shown)
                window.makeKeyAndVisible()
                RunLoop.main.run(until: Date().addingTimeInterval(1.5))
                let image = UIGraphicsImageRenderer(bounds: window.bounds).image { _ in window.drawHierarchy(in: window.bounds, afterScreenUpdates: true) }
                let png = try XCTUnwrap(image.pngData())
                XCTAssert(pictures.insert(png).inserted, "\(name)\(suffix) is blank or shows another screen")
                try png.write(to: folder.appendingPathComponent("\(name)\(suffix).png"))
                window.isHidden = true
            }
        }
    }

    private func feed(_ s: LoggerSession) {
        let now = Date(), utc = Int(now.timeIntervalSince1970)
        let modules = (1...18).map { String(format: "batt_mod_t_%02d=%.1f", $0, 21 + Double($0 % 5) * 0.4) }.joined(separator: ",")
        let status = #"status {"state":"active","vbat":14.21,"pending":true,"wifi":"","upload_s":5400,"jolt_s":-1,"uptime_s":5321,"rounds":118,"fw":"1.2.0+abc1234","heap":81234,"pairing":false,"vehicle":"car","card":false,"trip_s":-1,"charge_s":-1,"wifi_err":"","store":"flash","buf_pct":34,"lost":0,"upload_err":"HTTP 401","reset":"power-on"}"#
        let lines = [
            "hello 1.2.0+abc1234 OBD2-Logger", status,
            "live 5321000 gps_lat=52.52,gps_lon=13.40,soc_raw=180,voltage_v=398.5,current_a=-12.31,soc_pct=73.4,soc_bms_pct=71.2,power_kw=-4.9,range_km=312,outside_temp_c=7.5,batt_temp_max_c=23.4,batt_temp_min_c=21.1,cell_max_v=3.912,cell_min_v=3.898,aux12_v=14.3,aux12_soc_pct=92,odometer_km=12345,energy_content_kwh=56.4,battery_kwh=77,speed_kmh=0,\(modules)",
            "trip 1000 duration_s=2400i,soc_start=80,soc_end=68,odo_start=12300,odo_end=12342,distance_km=42.1,energy_kwh=8.7,recup_kwh=1.9,kwh_per_100km=20.7,speed_max_kmh=118,climb_m=412,descent_m=386,recup_eff_pct=93.8,outside_temp_c=7.5,lat_start=52.52,lon_start=13.40,lat_end=52.39,lon_end=13.06,start_utc_s=\(utc - 90000)i",
            "charge 2000 duration_s=5400i,soc_start=42,soc_end=80,energy_kwh=29.3,power_max_kw=11.1,power_avg_kw=10.8,dc=0i,lat=52.52,lon=13.40,start_utc_s=\(utc - 50000)i",
            "trip 3000 duration_s=900i,soc_start=75,soc_end=73,distance_km=9.4,energy_kwh=1.6,recup_kwh=0.5,kwh_per_100km=17.0,speed_max_kmh=72,start_utc_s=\(utc - 7200)i",
            "meta wifi1_ssid str 0 32 0", "cfg wifi1_ssid=Home", "meta wifi1_pass str 0 64 1", "cfg wifi1_pass=***",
            "meta wifi2_ssid str 0 32 0", "cfg wifi2_ssid=", "meta wifi2_pass str 0 64 1", "cfg wifi2_pass=",
            "meta influx_url str 0 127 0", "cfg influx_url=https://influx.example.org", "meta influx_token str 0 159 1", "cfg influx_token=***",
            "meta jolt_url str 0 127 0", "cfg jolt_url=https://jolt.example.org",
            "meta car2x int 0 1 0", "cfg car2x=0", "meta ble int 0 1 0", "cfg ble=1", "meta ble_pin int 0 999999 1", "cfg ble_pin=***",
            "meta interval_s int 1 3600 0", "cfg interval_s=5", "cfg-end saved",
        ]
        for l in lines { _ = s.apply(l, now: now) }
        s.beginFaultScan()
        for l in ["dtc BMS 2", "dtc-code BMS 0A1F00 08", "dtc-code BMS C10100 09", "dtc CLIMATE none", "dtc VEHICLE 0", "dtc-end 2 2"] { _ = s.apply(l, now: now) }
    }
}
