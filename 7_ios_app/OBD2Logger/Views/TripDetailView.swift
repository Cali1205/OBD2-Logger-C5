import MapKit
import SwiftUI

/// One trip or charge: where on the map, the rest in words.
struct TripDetailView: View {
    let summary: Summary
    @AppStorage("vehicle_mass_kg") private var mass = 2600.0
    @FocusState private var typing: Bool

    private struct Place: Identifiable {
        let id: String
        let coordinate: CLLocationCoordinate2D
    }

    var body: some View {
        let places = self.places
        let more = summary.reading.fields.filter { !Self.known.contains($0.name) }
        List {
            if !places.isEmpty {
                Section {
                    Map(initialPosition: .automatic, interactionModes: []) {
                        ForEach(places) { p in Marker(p.id, coordinate: p.coordinate) }
                    }
                    .frame(height: 220)
                    .listRowInsets(EdgeInsets())
                    Button("Open in Maps", systemImage: "map") { openInMaps(places) }
                }
            }
            Section {
                ForEach(rows, id: \.0) { row in
                    LabeledContent(row.0, value: row.1)
                }
            }
            if summary.kind == .trip { hills }
            if !more.isEmpty {
                Section("More") {
                    ForEach(more, id: \.name) { f in
                        LabeledContent(f.name, value: Format.value(f.value, decimals: 2))
                    }
                }
            }
        }
        .navigationTitle(summary.kind == .trip ? "Trip" : "Charging session")
        .navigationBarTitleDisplayMode(.inline)
        .toolbar {
            ToolbarItemGroup(placement: .keyboard) {
                Spacer()
                Button("Done") { typing = false }
            }
        }
    }

    @ViewBuilder private var hills: some View {
        if summary.reading["climb_m"] != nil {
            let h = Hills(summary.reading, massKg: mass)
            Section {
                if let h {
                    LabeledContent("Uphill", value: "\(Format.value(h.climbM, decimals: 0)) m")
                    LabeledContent("Downhill", value: "\(Format.value(h.descentM, decimals: 0)) m")
                    LabeledContent("Energy for the hills", value: "\(Format.value(h.energyKwh, decimals: 2)) kWh")
                    if let c = h.flatPer100km {
                        LabeledContent("Consumption without them", value: "\(Format.value(c, decimals: 1)) kWh/100 km")
                    }
                }
                LabeledContent("Vehicle weight (kg)") {
                    TextField("2600", value: $mass, format: .number)
                        .keyboardType(.numberPad)
                        .multilineTextAlignment(.trailing)
                        .focused($typing)
                        .accessibilityLabel("Vehicle weight in kilograms")
                }
            } header: {
                Text("Hills")
            } footer: {
                Text("Estimated from the weight with load. Uphill it has to be lifted, downhill the recuperation brings most of that back. Below zero: the trip ended lower than it began.")
            }
        }
    }

    private var places: [Place] {
        func place(_ title: String, _ lat: String, _ lon: String) -> Place? {
            guard let a = summary.reading[lat], let b = summary.reading[lon] else { return nil }
            return Place(id: title, coordinate: CLLocationCoordinate2D(latitude: a, longitude: b))
        }
        if summary.kind == .trip {
            return [place("Start", "lat_start", "lon_start"), place("Destination", "lat_end", "lon_end")].compactMap { $0 }
        }
        return [place("Charging location", "lat", "lon")].compactMap { $0 }
    }

    private func openInMaps(_ places: [Place]) {
        let items = places.map { p in
            let item = MKMapItem(placemark: MKPlacemark(coordinate: p.coordinate))
            item.name = p.id
            return item
        }
        MKMapItem.openMaps(with: items, launchOptions: nil)
    }

    private static let known = Set(TripStats.columns)

    private var rows: [(String, String)] {
        let r = summary.reading
        var rows: [(String, String)] = []
        func add(_ title: String, _ name: String, _ unit: String, decimals: Int = 1) {
            if let v = r[name] { rows.append((title, "\(Format.value(v, decimals: decimals)) \(unit)")) }
        }
        rows.append(("Started", summary.started?.formatted(date: .abbreviated, time: .shortened) ?? "Date unknown"))
        if let d = r["duration_s"] { rows.append(("Duration", Format.duration(Int(d)))) }
        add("Distance", "distance_km", "km")
        if let a = r["soc_start"], let b = r["soc_end"] { rows.append(("Charge", "\(Int(a.rounded())) → \(Int(b.rounded())) %")) }
        if summary.kind == .charge, let dc = r["dc"] { rows.append(("Type", dc == 1 ? "DC" : "AC")) }
        add("Consumption", "kwh_per_100km", "kWh/100 km")
        add(summary.kind == .trip ? "Energy used" : "Energy charged", "energy_kwh", "kWh")
        if let back = r["recup_kwh"] {
            var text = "\(Format.value(back, decimals: 1)) kWh"
            if let used = r["energy_kwh"], used + back > 0 { text += " (\(Format.value(back / (used + back) * 100, decimals: 0)) % of what was drawn)" }
            rows.append(("Recuperated", text))
        }
        add("Recuperation efficiency", "recup_eff_pct", "%", decimals: 0)
        add("Top speed", "speed_max_kmh", "km/h", decimals: 0)
        add("Highest power", "power_max_kw", "kW")
        add("Average power", "power_avg_kw", "kW")
        add("Outside temperature", "outside_temp_c", "°C")
        if let a = r["odo_start"], let b = r["odo_end"] {
            rows.append(("Odometer", "\(Format.value(a, decimals: 0)) → \(Format.value(b, decimals: 0)) km"))
        }
        return rows
    }
}
