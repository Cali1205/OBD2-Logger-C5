import MapKit
import SwiftUI

/// Live map of everything the logger hears over Car2X, with the own car marked. Only with the logger's Car2X build.
struct Car2XView: View {
    @Environment(LoggerLink.self) private var link
    @State private var position: MapCameraPosition = .automatic
    @State private var follow = true
    @State private var centered: (lat: Double, lon: Double)?
    @State private var distance = 1500.0          // camera height in metres, as the user last zoomed it
    @State private var picked: Picked?
    @State private var shown: [Station] = []      // taken on this view's clock: a redraw for every message is too much
    @State private var messages = 0
    @State private var now = Date()

    private var car2x: Car2X { link.car2x }

    var body: some View {
        NavigationStack {
            VStack(spacing: 0) {
                ConnectionBanner().padding(.horizontal)
                map
                footer
            }
            .navigationTitle("Car2X")
            .toolbar {
                ToolbarItem(placement: .topBarTrailing) {
                    Button { follow = true; centered = nil; followOwn() } label: {
                        Image(systemName: follow ? "location.fill" : "location")
                    }
                    .accessibilityLabel(follow ? "Following the own car" : "Follow the own car")
                }
            }
            .task {
                while !Task.isCancelled {
                    await refresh()
                    try? await Task.sleep(for: .seconds(2))
                }
            }
            .sheet(item: $picked) { StationDetail(id: $0.id).presentationDetents([.medium, .large]) }
        }
    }

    private var map: some View {
        Map(position: $position, interactionModes: .all) {
            ForEach(shown) { s in
                Annotation(car2x.isOwn(s) ? "You" : s.title,
                           coordinate: CLLocationCoordinate2D(latitude: s.latitude ?? 0, longitude: s.longitude ?? 0)) {
                    Button { picked = Picked(id: s.id) } label: {
                        StationPin(station: s, own: car2x.isOwn(s), active: s.isActive(at: now))
                    }
                    .buttonStyle(.plain)
                }
            }
        }
        .mapControls { MapCompass(); MapScaleView() }
        .onMapCameraChange { ctx in
            guard let c = centered else { return }     // until the first follow the camera shows everything
            distance = ctx.camera.distance
            // the user moved the map: stop following until the button asks again
            let p = ctx.camera.centerCoordinate
            if abs(p.latitude - c.lat) > 0.002 || abs(p.longitude - c.lon) > 0.003 { follow = false }
        }
    }

    private var footer: some View {
        VStack(spacing: 2) {
            if messages == 0 {
                Text("No Car2X messages yet. The logger receives them while the car drives.")
            } else {
                Text("Senders: \(shown.count) · messages: \(messages.formatted())")
            }
            if link.phase != .ready { Text("Not connected: the map shows what was heard last.") }
            Text("Shows other road users' positions: for looking, not for passing on.")
                .foregroundStyle(.secondary)
        }
        .font(.caption).multilineTextAlignment(.center)
        .padding(8)
        .frame(maxWidth: .infinity)
        .background(.bar)
    }

    @MainActor private func refresh() {
        now = Date()
        shown = car2x.visible
        messages = car2x.frames
        followOwn()
    }

    /// Keeps the own car in the middle; only after it moved a little. The zoom stays.
    private func followOwn() {
        guard follow, let s = shown.first(where: { car2x.isOwn($0) }), let lat = s.latitude, let lon = s.longitude else { return }
        if let c = centered, abs(c.lat - lat) < 0.0002, abs(c.lon - lon) < 0.0003 { return }
        centered = (lat, lon)
        withAnimation {
            position = .camera(MapCamera(centerCoordinate: CLLocationCoordinate2D(latitude: lat, longitude: lon), distance: distance))
        }
    }
}

private struct Picked: Identifiable { let id: UInt64 }

extension MsgType {
    var color: Color {
        Color(red: Double(rgb >> 16 & 0xFF) / 255, green: Double(rgb >> 8 & 0xFF) / 255, blue: Double(rgb & 0xFF) / 255)
    }
}

/// A round marker: the sender's kind, an arrow for its heading, red ring when braking, orange dots for the blinkers.
struct StationPin: View {
    let station: Station
    let own: Bool
    let active: Bool

    var body: some View {
        let s = station
        let color: Color = !active ? .gray : own ? .blue : s.isEmergency ? .red : s.msgType.color
        ZStack {
            if let h = s.headingDeg, s.msgType == .cam {
                Image(systemName: "location.north.fill")
                    .font(.system(size: 11)).foregroundStyle(color)
                    .offset(y: -20).rotationEffect(.degrees(h))
            }
            Circle().fill(color).frame(width: own ? 30 : 24, height: own ? 30 : 24)
            Image(systemName: StationClass.symbol(for: s.stationType) ?? s.msgType.symbol)
                .font(.system(size: own ? 14 : 11, weight: .semibold)).foregroundStyle(.white)
            if s.braking { Circle().stroke(.red, lineWidth: 3).frame(width: 34, height: 34) }
            HStack(spacing: 30) {
                Circle().fill(s.blinkLeft ? .orange : .clear).frame(width: 7, height: 7)
                Circle().fill(s.blinkRight ? .orange : .clear).frame(width: 7, height: 7)
            }
        }
        .frame(width: 44, height: 44)
        .contentShape(Rectangle())
        .opacity(active ? 1 : 0.6)
        .accessibilityElement()
        .accessibilityLabel(spoken)
    }

    private var spoken: String {
        let s = station
        var words = [own ? "Own car, \(s.title)" : s.title]
        if s.isEmergency { words.append("emergency vehicle") }
        if s.braking { words.append("braking") }
        if s.blinkLeft && s.blinkRight { words.append("both indicators blinking") }
        else if s.blinkLeft { words.append("indicating left") }
        else if s.blinkRight { words.append("indicating right") }
        if !active { words.append("not heard lately") }
        return words.joined(separator: ", ")
    }
}
