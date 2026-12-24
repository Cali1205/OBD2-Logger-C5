/* Sums over the kept trips and charges, and their CSV export. */
import Foundation

struct TripStats: Equatable {
    private(set) var trips = 0
    private(set) var distanceKm = 0.0
    private(set) var energyKwh = 0.0
    private(set) var recupKwh = 0.0
    private(set) var durationS = 0.0
    private(set) var charges = 0
    private(set) var dcCharges = 0
    private(set) var acKwh = 0.0
    private(set) var dcKwh = 0.0
    private var measuredKwh = 0.0          // of the trips that know both energy and distance
    private var measuredKm = 0.0

    var chargedKwh: Double { acKwh + dcKwh }
    var consumption: Double? { measuredKm >= 1 ? measuredKwh / measuredKm * 100 : nil }     // kWh/100 km
    func cost(perKwh price: Double) -> Double { chargedKwh * price }

    init(_ summaries: [Summary]) {
        for s in summaries {
            let r = s.reading
            switch s.kind {
            case .trip:
                trips += 1
                distanceKm += r["distance_km"] ?? 0
                energyKwh += r["energy_kwh"] ?? 0
                recupKwh += r["recup_kwh"] ?? 0
                durationS += r["duration_s"] ?? 0
                if let e = r["energy_kwh"], let km = r["distance_km"] { measuredKwh += e; measuredKm += km }
            case .charge:
                charges += 1
                if r["dc"] == 1 { dcCharges += 1; dcKwh += r["energy_kwh"] ?? 0 }
                else { acKwh += r["energy_kwh"] ?? 0 }
            }
        }
    }

    struct Month: Identifiable, Equatable {
        let start: Date
        let stats: TripStats
        var id: Date { start }
    }

    /// Newest month first. Summaries without a date are only in the total.
    static func months(_ summaries: [Summary], calendar: Calendar) -> [Month] {
        let dated = summaries.compactMap { s in
            s.started.flatMap { calendar.dateInterval(of: .month, for: $0) }.map { (month: $0.start, summary: s) }
        }
        return Dictionary(grouping: dated, by: \.month)
            .map { Month(start: $0.key, stats: TripStats($0.value.map(\.summary))) }
            .sorted { $0.start > $1.start }
    }

    // every field session.c writes into a trip or a charge
    private static let columns = ["duration_s", "soc_start", "soc_end", "odo_start", "odo_end", "distance_km", "energy_kwh",
        "recup_kwh", "kwh_per_100km", "speed_max_kmh", "power_max_kw", "power_avg_kw", "dc", "lat_start", "lon_start",
        "lat_end", "lon_end", "lat", "lon", "outside_temp_c"]

    static func csv(_ summaries: [Summary]) -> String {
        let iso = ISO8601DateFormatter()
        var rows = [["start", "kind"] + columns]
        for s in summaries {
            rows.append([s.started.map { iso.string(from: $0) } ?? "", s.kind.rawValue] + columns.map { name in
                s.reading[name].map { v in v == v.rounded() && abs(v) < 1e15 ? String(Int(v)) : String(v) } ?? ""
            })
        }
        return rows.map { $0.map(csvField).joined(separator: ",") + "\r\n" }.joined()
    }

    static func csvField(_ s: String) -> String {
        guard s.contains(where: { $0 == "," || $0 == "\"" || $0.isNewline }) else { return s }
        return "\"" + s.replacingOccurrences(of: "\"", with: "\"\"") + "\""
    }
}
