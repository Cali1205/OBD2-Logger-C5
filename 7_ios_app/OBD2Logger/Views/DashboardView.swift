import MapKit
import SwiftUI

struct DashboardView: View {
    @Environment(LoggerLink.self) private var link

    private var r: Reading? { link.latest }

    var body: some View {
        NavigationStack {
            ScrollView {
                VStack(spacing: 16) {
                    ConnectionBanner()
                    SocRing(soc: r?["soc_pct"], power: r?["power_kw"])
                        .frame(height: 220)
                        .padding(.top, 8)
                    LazyVGrid(columns: [GridItem(.flexible()), GridItem(.flexible())], spacing: 12) {
                        Tile(name: "range_km", title: "Reichweite", symbol: "road.lanes")
                        Tile(name: "speed_kmh", title: "Tempo", symbol: "speedometer")
                        Tile(name: "voltage_v", title: "HV-Spannung", symbol: "bolt")
                        Tile(name: "current_a", title: "HV-Strom", symbol: "arrow.left.arrow.right")
                        Tile(name: "batt_temp_max_c", title: "Akku max.", symbol: "thermometer.high")
                        Tile(name: "outside_temp_c", title: "Außen", symbol: "thermometer.sun")
                        Tile(name: "aux12_v", fallback: "vbat_v", title: "12 V", symbol: "minus.plus.batteryblock")
                        Tile(name: "odometer_km", title: "Kilometerstand", symbol: "gauge.with.dots.needle.bottom.50percent")
                    }
                    if let lat = r?["gps_lat"], let lon = r?["gps_lon"] {
                        CarMap(coordinate: CLLocationCoordinate2D(latitude: lat, longitude: lon))
                    }
                    if let at = link.latestAt {
                        Text("Stand \(at.formatted(date: .omitted, time: .standard))")
                            .font(.caption).foregroundStyle(.secondary)
                    }
                }
                .padding()
            }
            .navigationTitle(link.deviceName ?? "Auto")
            .toolbar {
                ToolbarItem(placement: .topBarTrailing) {
                    if let s = link.status {
                        let st = Format.state(s.state)
                        Label(st.0, systemImage: st.2).labelStyle(.iconOnly).foregroundStyle(st.1)
                            .accessibilityLabel(st.0)
                    }
                }
            }
        }
    }
}

/// Charge level as a ring; the power below says which way the energy flows.
struct SocRing: View {
    let soc: Double?
    let power: Double?

    var body: some View {
        let frac = min(max((soc ?? 0) / 100, 0), 1)
        let color: Color = frac < 0.15 ? .red : frac < 0.3 ? .orange : .green
        ZStack {
            Circle().stroke(.quaternary, lineWidth: 18)
            Circle()
                .trim(from: 0, to: frac)
                .stroke(color.gradient, style: StrokeStyle(lineWidth: 18, lineCap: .round))
                .rotationEffect(.degrees(-90))
                .animation(.smooth(duration: 0.6), value: frac)
            VStack(spacing: 4) {
                Text(soc.map { "\(Format.value($0, decimals: 1)) %" } ?? "– %")
                    .font(.system(size: 44, weight: .semibold, design: .rounded))
                    .contentTransition(.numericText())
                Text("Ladestand").font(.subheadline).foregroundStyle(.secondary)
                if let p = power {
                    // the firmware's convention: current into the battery is positive
                    Label("\(Format.value(abs(p), decimals: 1)) kW", systemImage: p > 0.3 ? "bolt.fill" : "arrow.down.right")
                        .font(.headline)
                        .foregroundStyle(p > 0.3 ? .green : .primary)
                        .accessibilityLabel(p > 0.3 ? "Lädt mit \(Format.value(p, decimals: 1)) Kilowatt" : "Verbraucht \(Format.value(abs(p), decimals: 1)) Kilowatt")
                }
            }
        }
        .accessibilityElement(children: .combine)
    }
}

struct Tile: View {
    @Environment(LoggerLink.self) private var link
    let name: String
    var fallback: String? = nil
    let title: String
    let symbol: String

    var body: some View {
        let key = link.latest?[name] != nil ? name : (fallback ?? name)
        NavigationLink {
            SignalDetail(name: key)
        } label: {
            VStack(alignment: .leading, spacing: 6) {
                Label(title, systemImage: symbol).font(.caption).foregroundStyle(.secondary)
                Text(Format.signal(key, link.latest?[key]))
                    .font(.title3.weight(.semibold)).monospacedDigit()
                    .lineLimit(1).minimumScaleFactor(0.6)
            }
            .frame(maxWidth: .infinity, alignment: .leading)
            .padding(12)
            .background(.background.secondary, in: RoundedRectangle(cornerRadius: 14))
        }
        .buttonStyle(.plain)
    }
}

struct CarMap: View {
    let coordinate: CLLocationCoordinate2D

    var body: some View {
        Map(initialPosition: .region(MKCoordinateRegion(center: coordinate, latitudinalMeters: 800, longitudinalMeters: 800))) {
            Marker("Auto", systemImage: "car.fill", coordinate: coordinate)
        }
        .frame(height: 200)
        .clipShape(RoundedRectangle(cornerRadius: 14))
        .overlay(alignment: .topLeading) {
            Text("GPS des Autos").font(.caption2).padding(6)
                .background(.thinMaterial, in: Capsule()).padding(8)
        }
    }
}
