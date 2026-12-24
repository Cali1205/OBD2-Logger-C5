import MapKit
import SwiftUI

struct DashboardView: View {
    var body: some View {
        NavigationStack {
            CarPage()
        }
    }
}

private struct CarPage: View {
    @Environment(LoggerLink.self) private var link
    @Environment(\.dynamicTypeSize) private var typeSize

    private var signals: SignalStore { link.session.signals }
    private var status: LoggerStatus? { link.phase == .ready ? link.session.status : nil }

    /// Are the values from just now? Otherwise everything is shown as last known.
    private var live: Bool { link.phase == .ready && !signals.isStale("soc_pct", now: Clock.shared.now) }

    private func current(_ name: String) -> Double? {
        link.phase == .ready && !signals.isStale(name, now: Clock.shared.now) ? signals[name] : nil
    }

    var body: some View {
        ScrollView {
            VStack(spacing: 16) {
                ConnectionBanner()
                header
                if CarSummary.isCharging(powerKw: current("power_kw"), chargeS: status?.charge_s, speed: current("speed_kmh")) && live {
                    ChargingCard(powerKw: current("power_kw"))
                }
                SessionLine()
                tiles
                batteryCard
                if let lat = signals["gps_lat"], let lon = signals["gps_lon"] {
                    CarMap(lat: lat, lon: lon, staleSince: current("gps_lat") == nil ? signals.date(of: "gps_lat") : nil)
                }
            }
            .padding()
        }
        .navigationTitle(link.session.deviceName ?? "Car")
    }

    private var header: some View {
        VStack(spacing: 8) {
            SocRing(soc: signals["soc_pct"], live: live)
            if let range = signals["range_km"] {
                Text("Range \(Format.signal("range_km", range))")
                    .font(.title2.weight(.semibold)).monospacedDigit()
                    .foregroundStyle(live ? Color.primary : Color.secondary)
            }
            if live {
                if let line = CarSummary.powerLine(kw: current("power_kw"), chargeS: status?.charge_s, speed: current("speed_kmh")) {
                    Label(line.text, systemImage: line.symbol).font(.headline).monospacedDigit()
                }
            } else if let at = signals.date(of: "soc_pct") ?? signals.latestAt {
                HStack(spacing: 4) {
                    Image(systemName: "clock").accessibilityHidden(true)
                    Text("Last known,")
                    AgeText(at)
                }
                .font(.subheadline).foregroundStyle(.secondary)
                .accessibilityElement(children: .combine)
            } else {
                Text("No values yet. They arrive while the car is on or charging.")
                    .font(.subheadline).foregroundStyle(.secondary).multilineTextAlignment(.center)
            }
        }
    }

    private var tiles: some View {
        let driving = live && ((current("speed_kmh") ?? 0) > 0 || (status?.trip_s ?? -1) >= 0)
        let columns = Array(repeating: GridItem(.flexible(), spacing: 12), count: typeSize.isAccessibilitySize ? 1 : 2)
        return LazyVGrid(columns: columns, spacing: 12) {
            if driving {
                Tile(name: "speed_kmh", title: "Speed", symbol: "speedometer", liveOnly: true)
                Tile(name: "aux_load_kw", title: "Auxiliary load", symbol: "powerplug")
            }
            Tile(name: "outside_temp_c", title: "Outside", symbol: "thermometer.sun")
            Tile(name: "batt_temp_max_c", fallback: "batterie_c", title: "Battery temperature", symbol: "thermometer.medium")
            if !driving {
                Tile(name: "aux12_v", fallback: "vbat_v", title: "12 V battery", symbol: "minus.plus.batteryblock")
                Tile(name: "odometer_km", title: "Odometer", symbol: "gauge.with.dots.needle.bottom.50percent")
            }
        }
    }

    private var batteryCard: some View {
        let line = CarSummary.batteryLine(tempMin: signals["batt_temp_min_c"], tempMax: signals["batt_temp_max_c"],
                                          cellMax: signals["cell_max_v"], cellMin: signals["cell_min_v"])
        return NavigationLink {
            BatteryView()
        } label: {
            HStack {
                VStack(alignment: .leading, spacing: 4) {
                    Label("Battery", systemImage: "battery.100").font(.headline)
                    Text(line ?? "Cells and temperatures").font(.subheadline).foregroundStyle(.secondary)
                }
                Spacer()
                Image(systemName: "chevron.right").foregroundStyle(.secondary).accessibilityHidden(true)
            }
            .frame(maxWidth: .infinity, minHeight: 44, alignment: .leading)
            .card()
        }
        .buttonStyle(.plain)
    }
}

private struct ChargingCard: View {
    @Environment(LoggerLink.self) private var link
    let powerKw: Double?

    var body: some View {
        let signals = link.session.signals
        let now = Clock.shared.now
        func time(to target: Double) -> String? {
            let minutes = ChargeEstimate.minutes(to: target, soc: signals["soc_pct"], powerKw: powerKw,
                                                 energyContentKwh: signals["energy_content_kwh"], batteryKwh: signals["battery_kwh"])
            return CarSummary.chargeTime(minutes: minutes, now: now)
        }
        return VStack(alignment: .leading, spacing: 8) {
            Label("Charging", systemImage: "bolt.car").font(.headline)
            if let p = powerKw { row("Power", "\(Format.value(p, decimals: 1)) kW") }
            if let t = time(to: 80) { row("80 %", t) }
            if let t = time(to: 100) { row("100 %", t) }
            // ChargeEstimate gives no time above 80 % at DC power
            if (powerKw ?? 0) > 22 {
                Text("Fast charging slows down above 80 %.").font(.footnote).foregroundStyle(.secondary)
            }
            if let a = signals["charge_limit_a"] { row("Charge limit", Format.signal("charge_limit_a", a)) }
        }
        .frame(maxWidth: .infinity, alignment: .leading)
        .card()
    }

    private func row(_ title: String, _ value: String) -> some View {
        ViewThatFits(in: .horizontal) {
            HStack {
                Text(title).foregroundStyle(.secondary)
                Spacer()
                Text(value).monospacedDigit()
            }
            VStack(alignment: .leading) {
                Text(title).foregroundStyle(.secondary)
                Text(value).monospacedDigit()
            }
        }
        .accessibilityElement(children: .combine)
    }
}

/// Is a trip or charge being recorded right now? Trips are the logger's business, the app only watches.
private struct SessionLine: View {
    @Environment(LoggerLink.self) private var link

    var body: some View {
        let note = CarSummary.session(ready: link.phase == .ready, status: link.session.status, statusAt: link.session.statusAt)
        let other = Format.state(link.session.status?.loggerState ?? .boot)
        Label(note?.text ?? other.0, systemImage: note?.symbol ?? other.2)
            .font(.subheadline.weight(.medium))
            .foregroundStyle(note.map { color($0.tone) } ?? other.1)
            .frame(maxWidth: .infinity, alignment: .leading)
            .card()
    }

    private func color(_ tone: CarSummary.Tone) -> Color {
        switch tone {
        case .recording: return .green
        case .neutral: return .secondary
        case .parked: return .indigo
        }
    }
}

/// Charge level as a ring; grey when the value is not from just now.
private struct SocRing: View {
    let soc: Double?
    let live: Bool
    @ScaledMetric(relativeTo: .largeTitle) private var diameter: CGFloat = 200

    var body: some View {
        let frac = min(max((soc ?? 0) / 100, 0), 1)
        let color: Color = !live ? .gray : frac < 0.15 ? .red : frac < 0.3 ? .orange : .green
        ZStack {
            Circle().stroke(.quaternary, lineWidth: 16)
            Circle()
                .trim(from: 0, to: frac)
                .stroke(color, style: StrokeStyle(lineWidth: 16, lineCap: .round))
                .rotationEffect(.degrees(-90))
                .animation(.smooth, value: frac)
            VStack(spacing: 4) {
                Text(soc.map { "\(Format.value($0, decimals: 1)) %" } ?? "– %")
                    .font(.largeTitle.weight(.semibold)).monospacedDigit()
                    .foregroundStyle(live ? Color.primary : Color.secondary)
                    .contentTransition(.numericText())
                Text("Charge").font(.subheadline).foregroundStyle(.secondary)
            }
            .lineLimit(1).minimumScaleFactor(0.4)
            .padding(24)
        }
        .aspectRatio(1, contentMode: .fit)
        .frame(maxWidth: diameter)
        .padding(8)
        .accessibilityElement(children: .combine)
    }
}

private struct Tile: View {
    @Environment(LoggerLink.self) private var link
    let name: String
    var fallback: String? = nil
    let title: String
    let symbol: String
    var liveOnly = false

    var body: some View {
        let signals = link.session.signals
        let key = signals[name] != nil ? name : (fallback ?? name)
        let stale = link.phase != .ready || signals.isStale(key, now: Clock.shared.now)
        NavigationLink {
            SignalDetail(name: key)
        } label: {
            VStack(alignment: .leading, spacing: 6) {
                Label(title, systemImage: symbol).font(.caption).foregroundStyle(.secondary)
                Text(Format.signal(key, stale && liveOnly ? nil : signals[key]))
                    .font(.title3.weight(.semibold)).monospacedDigit()
                    .foregroundStyle(stale ? Color.secondary : Color.primary)
                if stale, !liveOnly, let at = signals.date(of: key) {
                    AgeText(at).font(.caption2).foregroundStyle(.secondary)
                }
            }
            .frame(maxWidth: .infinity, minHeight: 44, alignment: .leading)
            .card()
            .accessibilityElement(children: .combine)
        }
        .buttonStyle(.plain)
    }
}

/// Where the car is: the map follows it, a tap leads there on foot.
private struct CarMap: View {
    let lat: Double
    let lon: Double
    let staleSince: Date?
    @State private var camera = MapCameraPosition.automatic

    private var coordinate: CLLocationCoordinate2D { CLLocationCoordinate2D(latitude: lat, longitude: lon) }

    var body: some View {
        Map(position: $camera, interactionModes: []) {
            Marker("Car", systemImage: "car.fill", coordinate: coordinate)
        }
        .frame(height: 200)
        .allowsHitTesting(false)
        .accessibilityHidden(true)
        .overlay {
            Button(action: walkThere) {
                Color.clear.contentShape(Rectangle())
            }
            .accessibilityLabel(Text("Where is my car: walking directions in Apple Maps"))
        }
        .overlay(alignment: .topLeading) {
            VStack(alignment: .leading) {
                Label("Where is my car", systemImage: "figure.walk")
                if let at = staleSince {
                    HStack(spacing: 4) {
                        Text("Position from")
                        AgeText(at)
                    }
                    .foregroundStyle(.secondary)
                }
            }
            .font(.caption)
            .padding(8)
            .background(.thinMaterial, in: RoundedRectangle(cornerRadius: 8))
            .padding(8)
            .allowsHitTesting(false)
        }
        .clipShape(RoundedRectangle(cornerRadius: 14))
        .onChange(of: [lat, lon], initial: true) {
            camera = .region(MKCoordinateRegion(center: coordinate, latitudinalMeters: 800, longitudinalMeters: 800))
        }
    }

    private func walkThere() {
        let item = MKMapItem(placemark: MKPlacemark(coordinate: coordinate))
        item.name = "Car"
        item.openInMaps(launchOptions: [MKLaunchOptionsDirectionsModeKey: MKLaunchOptionsDirectionsModeWalking])
    }
}
