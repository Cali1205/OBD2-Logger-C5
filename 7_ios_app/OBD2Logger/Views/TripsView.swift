import MapKit
import SwiftUI

/// Trips and charges the logger closed, kept in the app. The logger hands over the last eight on every connect.
struct TripsView: View {
    @Environment(LoggerLink.self) private var link

    var body: some View {
        NavigationStack {
            List(link.session.summaries) { s in
                NavigationLink { SummaryDetail(summary: s) } label: { SummaryRow(summary: s) }
            }
            .navigationTitle("Trips & charging")
            .overlay {
                if link.session.summaries.isEmpty {
                    ContentUnavailableView("Nothing finished yet", systemImage: "road.lanes",
                                           description: Text("A trip ends after 5 minutes of standstill, a charging session 2 minutes after the charging current stops. The logger keeps the last eight and hands them over when the app connects."))
                }
            }
        }
    }
}

struct SummaryRow: View {
    let summary: Summary

    var body: some View {
        let r = summary.reading
        HStack(spacing: 12) {
            Image(systemName: summary.kind == .trip ? "car.fill" : "bolt.car.fill")
                .foregroundStyle(summary.kind == .trip ? Color.blue : Color.green)
                .frame(width: 28)
            VStack(alignment: .leading, spacing: 2) {
                Text(summary.kind == .trip ? "Trip" : (r["dc"] == 1 ? "Fast charging (DC)" : "Charging (AC)")).font(.headline)
                Text(subtitle).font(.subheadline).foregroundStyle(.secondary)
            }
            Spacer()
            Text(summary.ended?.formatted(date: .abbreviated, time: .shortened) ?? "date unknown").font(.caption).foregroundStyle(.secondary)
        }
    }

    private var subtitle: String {
        let r = summary.reading
        var parts: [String] = []
        if let d = r["duration_s"] { parts.append(Format.duration(Int(d))) }
        if summary.kind == .trip, let km = r["distance_km"] { parts.append("\(Format.value(km, decimals: 1)) km") }
        if let e = r["energy_kwh"] { parts.append("\(Format.value(e, decimals: 1)) kWh") }
        if let a = r["soc_start"], let b = r["soc_end"] { parts.append("\(Int(a.rounded())) → \(Int(b.rounded())) %") }
        return parts.joined(separator: " · ")
    }
}

struct SummaryDetail: View {
    let summary: Summary

    var body: some View {
        let r = summary.reading
        List {
            if let map = mapPoints {
                Map(initialPosition: .automatic) {
                    ForEach(map, id: \.0) { p in Marker(p.0, coordinate: p.1) }
                }
                .frame(height: 220)
                .listRowInsets(EdgeInsets())
            }
            Section {
                ForEach(r.fields, id: \.name) { f in
                    LabeledContent(label(f.name), value: Format.value(f.value, decimals: f.name.hasPrefix("lat") || f.name.hasPrefix("lon") ? 6 : 2))
                }
            }
        }
        .navigationTitle(summary.kind == .trip ? "Trip" : "Charging session")
    }

    private var mapPoints: [(String, CLLocationCoordinate2D)]? {
        let r = summary.reading
        if summary.kind == .trip, let a = r["lat_start"], let b = r["lon_start"], let c = r["lat_end"], let d = r["lon_end"] {
            return [("Start", .init(latitude: a, longitude: b)), ("Destination", .init(latitude: c, longitude: d))]
        }
        if let a = r["lat"], let b = r["lon"] { return [("Charging location", .init(latitude: a, longitude: b))] }
        return nil
    }

    private func label(_ n: String) -> String {
        [
            "duration_s": "Duration (s)", "soc_start": "State of charge start (%)", "soc_end": "State of charge end (%)",
            "odo_start": "Odometer start", "odo_end": "Odometer end", "distance_km": "Distance (km)",
            "energy_kwh": "Energy (kWh)", "recup_kwh": "Recuperated (kWh)", "kwh_per_100km": "Consumption (kWh/100 km)",
            "speed_max_kmh": "Top speed (km/h)", "outside_temp_c": "Outside temperature (°C)",
            "power_max_kw": "Power max. (kW)", "power_avg_kw": "Power average (kW)", "dc": "DC (1 = yes)",
            "lat_start": "Start latitude", "lon_start": "Start longitude", "lat_end": "Destination latitude", "lon_end": "Destination longitude",
            "lat": "Latitude", "lon": "Longitude",
        ][n] ?? n
    }
}
