import MapKit
import SwiftUI

/// Live map of everything the logger hears over Car2X, with the own car marked. Only with the logger's Car2X build.
struct Car2XView: View {
    @Environment(LoggerLink.self) private var link
    @State private var position: MapCameraPosition = .automatic
    @State private var follow = true
    @State private var centered: (lat: Double, lon: Double)?
    @State private var picked: UInt64?

    private var car2x: Car2X { link.car2x }

    var body: some View {
        NavigationStack {
            VStack(spacing: 0) {
                ConnectionBanner().padding(.horizontal)
                TimelineView(.periodic(from: .now, by: 2)) { tl in
                    let shown = car2x.visible
                    Map(position: $position, interactionModes: .all) {
                        ForEach(shown) { s in
                            Annotation(car2x.isOwn(s) ? "You" : s.title,
                                       coordinate: CLLocationCoordinate2D(latitude: s.latitude ?? 0, longitude: s.longitude ?? 0)) {
                                StationPin(station: s, own: car2x.isOwn(s), active: s.isActive(at: tl.date))
                                    .onTapGesture { picked = s.id }
                            }
                        }
                    }
                    .mapControls { MapCompass(); MapScaleView() }
                    .onMapCameraChange { ctx in
                        // the user moved the map: stop following until the button asks again
                        let p = ctx.camera.centerCoordinate
                        if let c = centered, abs(p.latitude - c.lat) > 0.002 || abs(p.longitude - c.lon) > 0.003 { follow = false }
                    }
                    .overlay(alignment: .bottom) { footer(shown.count, now: tl.date) }
                }
            }
            .navigationTitle("Car2X")
            .toolbar {
                ToolbarItem(placement: .topBarTrailing) {
                    Button { follow = true; centered = nil; followOwn() } label: {
                        Image(systemName: follow ? "location.fill" : "location")
                    }
                    .accessibilityLabel("Follow the own car")
                }
            }
            .onChange(of: car2x.frames) { followOwn() }
            .onChange(of: car2x.ownMac) { followOwn() }
            .sheet(item: Binding(get: { picked.map(Picked.init) }, set: { picked = $0?.id })) { p in
                StationDetail(id: p.id).presentationDetents([.medium, .large])
            }
        }
    }

    private func footer(_ shown: Int, now: Date) -> some View {
        VStack(spacing: 4) {
            if car2x.frames == 0 {
                Text("No Car2X messages yet. The logger receives them while the car drives.")
            } else {
                Text("\(shown) senders · \(car2x.frames) messages")
            }
            Text("Shows other road users' positions: for looking, not for passing on.")
                .foregroundStyle(.secondary)
        }
        .font(.footnote).multilineTextAlignment(.center)
        .padding(10).background(.thinMaterial, in: RoundedRectangle(cornerRadius: 12)).padding()
    }

    /// Keeps the own car in the middle; only after it moved a little, so the map is not redrawn for every message.
    private func followOwn() {
        guard follow, let s = car2x.visible.first(where: car2x.isOwn), let lat = s.latitude, let lon = s.longitude else { return }
        if let c = centered, abs(c.lat - lat) < 0.0002, abs(c.lon - lon) < 0.0003 { return }
        centered = (lat, lon)
        withAnimation {
            position = .region(MKCoordinateRegion(center: CLLocationCoordinate2D(latitude: lat, longitude: lon),
                                                  latitudinalMeters: 600, longitudinalMeters: 600))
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
        .opacity(active ? 1 : 0.6)
        .accessibilityElement()
        .accessibilityLabel(own ? "Own car, \(s.title)" : s.title)
    }
}

/// Every value decoded from one sender, kept up to date while the sheet is open.
struct StationDetail: View {
    @Environment(LoggerLink.self) private var link
    let id: UInt64

    var body: some View {
        NavigationStack {
            if let s = link.car2x.stations[id] {
                Form { sections(s) }
                    .navigationTitle(link.car2x.isOwn(s) ? "Own car" : s.title)
                    .navigationBarTitleDisplayMode(.inline)
            } else {
                ContentUnavailableView("Gone", systemImage: "dot.radiowaves.left.and.right",
                                       description: Text("Nothing heard from this sender for 10 minutes."))
            }
        }
    }

    @ViewBuilder private func sections(_ s: Station) -> some View {
        let c = s.cam
        Section("Movement") {
            row("Speed", s.speedMps.map { String(format: "%.1f km/h", $0 * 3.6) })
            row("Heading", s.headingDeg.map { String(format: "%.1f°", $0) })
            row("Direction", c?.driveDirection?.label)
            row("Altitude", s.altitudeM.map { String(format: "%.1f m", $0) })
            row("Position", s.latitude.flatMap { lat in s.longitude.map { String(format: "%.6f, %.6f", lat, $0) } })
            row("Lane", c?.lanePosition.map(String.init))
        }
        if let c {
            Section("Driving") {
                row("Longitudinal acceleration", c.longAccel.map { String(format: "%+.1f m/s²", $0) })
                row("Lateral acceleration", c.latAccel.map { String(format: "%+.1f m/s²", $0) })
                row("Vertical acceleration", c.vertAccel.map { String(format: "%+.1f m/s²", $0) })
                row("Yaw rate", c.yawRateDegPerSec.map { String(format: "%+.2f °/s", $0) })
                row("Curve radius", c.curveRadiusM.map { String(format: "%.0f m", $0) })
                row("Steering wheel", c.steeringWheelDeg.map { String(format: "%+.1f°", $0) })
            }
            Section("Pedals and assistants") {
                flags(c.control.map { k in
                    [("Brake pedal", k.contains(.brakePedal)), ("Gas pedal", k.contains(.gasPedal)),
                     ("ACC", k.contains(.acc)), ("Cruise control", k.contains(.cruiseControl)),
                     ("Speed limiter", k.contains(.speedLimiter)), ("Emergency brake", k.contains(.emergencyBrake)),
                     ("Collision warning", k.contains(.collisionWarning))]
                })
            }
            Section("Lights") {
                flags(c.lights.map { l in
                    [("Indicator left", l.contains(.leftTurn)), ("Indicator right", l.contains(.rightTurn)),
                     ("Low beam", l.contains(.lowBeam)), ("High beam", l.contains(.highBeam)),
                     ("Daytime running lights", l.contains(.daytime)), ("Fog light", l.contains(.fog)),
                     ("Parking lights", l.contains(.parking)), ("Reversing light", l.contains(.reverse))]
                })
            }
            Section("Vehicle") {
                row("Class", StationClass.label(for: s.stationType))
                row("Role", c.vehicleRole?.label)
                row("Size", c.lengthM.flatMap { l in c.widthM.map { String(format: "%.1f × %.1f m", l, $0) } })
                row("Performance class", c.performanceClass.map(String.init))
                row("Blue light", c.lightBar.map { $0 ? "on" : "off" })
                row("Siren", c.siren.map { $0 ? "on" : "off" })
                row("Path history points", c.pathHistoryCount.map(String.init))
            }
        }
        if let d = s.denmCause { Section("Hazard") { row("Cause", "\(d.label) \(d.sublabel)") } }
        Section("Radio") {
            row("Messages", s.msgType.label)
            row("Sender", s.mac)
            row("Station ID", String(format: "%012llX", s.id & 0xFFFF_FFFF_FFFF))
            row("Signed", s.secured.map { $0 ? "yes" : "no" })
            row("Received", "\(s.count)")
            row("Last heard", s.lastSeen.formatted(date: .omitted, time: .standard))
        }
    }

    @ViewBuilder private func row(_ name: String, _ value: String?) -> some View {
        if let value { LabeledContent(name, value: value) }
    }

    @ViewBuilder private func flags(_ list: [(String, Bool)]?) -> some View {
        if let list {
            ForEach(list, id: \.0) { f in
                LabeledContent(f.0) { Text(f.1 ? "on" : "off").foregroundStyle(f.1 ? .green : .secondary) }
            }
        } else {
            Text("Not sent by this vehicle").foregroundStyle(.secondary)
        }
    }
}
