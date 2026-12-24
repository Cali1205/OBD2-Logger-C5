import SwiftUI

/// Every value decoded from one sender, kept up to date while the sheet is open.
struct StationDetail: View {
    @Environment(LoggerLink.self) private var link
    @Environment(\.dismiss) private var dismiss
    let id: UInt64

    var body: some View {
        NavigationStack {
            Group {
                if let s = link.car2x.stations[id] {
                    Form { sections(s) }
                        .navigationTitle(link.car2x.isOwn(s) ? "Own car" : s.title)
                } else {
                    ContentUnavailableView("Gone", systemImage: "dot.radiowaves.left.and.right",
                                           description: Text("Nothing heard from this sender for 10 minutes."))
                }
            }
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .confirmationAction) { Button("Done") { dismiss() } }
            }
        }
    }

    @ViewBuilder private func sections(_ s: Station) -> some View {
        if let colour = phase(s.spatPhase) {
            Section("Traffic light") { row("First signal group", colour) }
        }
        movement(s)
        if let c = s.cam {
            driving(c)
            switches(c)
            vehicle(s, c)
        }
        if let d = s.denmCause { Section("Hazard") { row("Cause", "\(d.label) \(d.sublabel)") } }
        Section("Radio") {
            row("Messages", s.msgType.label)
            row("Sender", s.mac)
            row("Station ID", String(format: "%012llX", s.id & 0xFFFF_FFFF_FFFF))
            row("Signed", s.secured.map { $0 ? "yes" : "no" })
            row("Received", s.count.formatted())
            row("Last heard", s.lastSeen.formatted(date: .omitted, time: .standard))
        }
    }

    private func movement(_ s: Station) -> some View {
        Section("Movement") {
            row("Speed", num(s.speedMps.map { $0 * 3.6 }, 1, " km/h"))
            row("Heading", num(s.headingDeg, 1, "°"))
            row("Direction", s.cam?.driveDirection?.label)
            row("Altitude", num(s.altitudeM, 1, " m"))
            row("Position", s.latitude.flatMap { lat in s.longitude.map { "\(Format.value(lat, decimals: 6)) · \(Format.value($0, decimals: 6))" } })
            row("Lane", s.cam?.lanePosition.map(String.init))
        }
    }

    private func driving(_ c: CamParser.State) -> some View {
        Section("Driving") {
            row("Longitudinal acceleration", num(c.longAccel, 1, " m/s²", signed: true))
            row("Lateral acceleration", num(c.latAccel, 1, " m/s²", signed: true))
            row("Vertical acceleration", num(c.vertAccel, 1, " m/s²", signed: true))
            row("Yaw rate", num(c.yawRateDegPerSec, 2, " °/s", signed: true))
            row("Curve radius", num(c.curveRadiusM, 0, " m"))
            row("Steering wheel", num(c.steeringWheelDeg, 1, "°", signed: true))
        }
    }

    @ViewBuilder private func switches(_ c: CamParser.State) -> some View {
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
    }

    private func vehicle(_ s: Station, _ c: CamParser.State) -> some View {
        Section("Vehicle") {
            row("Class", StationClass.label(for: s.stationType))
            row("Role", c.vehicleRole?.label)
            row("Size", c.lengthM.flatMap { l in c.widthM.map { "\(Format.value(l, decimals: 1)) × \(Format.value($0, decimals: 1)) m" } })
            row("Performance class", c.performanceClass.map(String.init))
            row("Blue light", c.lightBar.map { $0 ? "on" : "off" })
            row("Siren", c.siren.map { $0 ? "on" : "off" })
            row("Path history points", c.pathHistoryCount.map(String.init))
        }
    }

    private func phase(_ p: SpatTemParser.Phase?) -> String? {
        switch p {
        case .red: "red"
        case .yellow: "yellow"
        case .green: "green"
        default: nil
        }
    }

    private func num(_ v: Double?, _ decimals: Int, _ unit: String, signed: Bool = false) -> String? {
        v.map { (signed && $0 > 0 ? "+" : "") + Format.value($0, decimals: decimals) + unit }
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
