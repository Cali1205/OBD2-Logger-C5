import MapKit
import SwiftUI

/// Trips and charges the logger closed while the app was connected. The full history is in InfluxDB.
struct TripsView: View {
    @Environment(LoggerLink.self) private var link

    var body: some View {
        NavigationStack {
            List(link.summaries) { s in
                NavigationLink { SummaryDetail(summary: s) } label: { SummaryRow(summary: s) }
            }
            .navigationTitle("Fahrten & Laden")
            .overlay {
                if link.summaries.isEmpty {
                    ContentUnavailableView("Noch nichts abgeschlossen", systemImage: "road.lanes",
                                           description: Text("Eine Fahrt endet nach 5 Minuten Stillstand, ein Ladevorgang 2 Minuten nach dem Ende des Ladestroms. Alle früheren stehen in InfluxDB."))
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
                Text(summary.kind == .trip ? "Fahrt" : (r["dc"] == 1 ? "Schnellladen (DC)" : "Laden (AC)")).font(.headline)
                Text(subtitle).font(.subheadline).foregroundStyle(.secondary)
            }
            Spacer()
            Text(summary.received.formatted(date: .omitted, time: .shortened)).font(.caption).foregroundStyle(.secondary)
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
        .navigationTitle(summary.kind == .trip ? "Fahrt" : "Ladevorgang")
    }

    private var mapPoints: [(String, CLLocationCoordinate2D)]? {
        let r = summary.reading
        if summary.kind == .trip, let a = r["lat_start"], let b = r["lon_start"], let c = r["lat_end"], let d = r["lon_end"] {
            return [("Start", .init(latitude: a, longitude: b)), ("Ziel", .init(latitude: c, longitude: d))]
        }
        if let a = r["lat"], let b = r["lon"] { return [("Ladeort", .init(latitude: a, longitude: b))] }
        return nil
    }

    private func label(_ n: String) -> String {
        [
            "duration_s": "Dauer (s)", "soc_start": "Ladestand Beginn (%)", "soc_end": "Ladestand Ende (%)",
            "odo_start": "km-Stand Beginn", "odo_end": "km-Stand Ende", "distance_km": "Strecke (km)",
            "energy_kwh": "Energie (kWh)", "recup_kwh": "Rekuperiert (kWh)", "kwh_per_100km": "Verbrauch (kWh/100 km)",
            "speed_max_kmh": "Höchsttempo (km/h)", "outside_temp_c": "Außentemperatur (°C)",
            "power_max_kw": "Leistung max. (kW)", "power_avg_kw": "Leistung Mittel (kW)", "dc": "DC (1 = ja)",
            "lat_start": "Start Breite", "lon_start": "Start Länge", "lat_end": "Ziel Breite", "lon_end": "Ziel Länge",
            "lat": "Breite", "lon": "Länge",
        ][n] ?? n
    }
}
