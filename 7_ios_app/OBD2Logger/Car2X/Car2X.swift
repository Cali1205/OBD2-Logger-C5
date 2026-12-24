/* Car2X as the logger hears it: every ITS-G5 frame comes over Bluetooth (the V2X2MAP stream format, see
 * FrameReader), the logger names the sender that is the own car ("v2x own <mac>"). */
import Foundation
import Observation

/// A sender heard on air: a vehicle (CAM), a roadside unit or traffic light (SPATEM/MAPEM), or a hazard (DENM).
struct Station: Identifiable {
    let id: UInt64
    var mac: String                   // 802.11 sender; a car changes it with its pseudonym every few minutes
    var msgType: MsgType
    var stationType: Int?
    var latitude: Double?
    var longitude: Double?
    var altitudeM: Double?
    var headingDeg: Double?
    var speedMps: Double?
    var secured: Bool?
    var spatPhase: SpatTemParser.Phase?
    var denmCause: DenmParser.Cause?
    var denmUntil: Date?              // the hazard lapses unless another DENM renews it
    var cam: CamParser.State?
    var lastSeen: Date
    var count = 0

    /// CAMs come at 1 to 10 Hz; the logger switches to WiFi for a few seconds when the car stands.
    func isActive(at now: Date) -> Bool { now.timeIntervalSince(lastSeen) < 15 }

    mutating func expireHazard(at now: Date) {
        guard let until = denmUntil, now >= until else { return }
        denmCause = nil; denmUntil = nil
        if msgType == .denm { msgType = .unknown }      // the next message says what the sender is
    }

    var braking: Bool { cam?.control?.contains(.brakePedal) == true || (cam?.longAccel ?? 0) <= -1.0 }
    var blinkLeft: Bool { cam?.lights?.contains(.leftTurn) == true }
    var blinkRight: Bool { cam?.lights?.contains(.rightTurn) == true }
    var isEmergency: Bool {
        cam?.lightBar == true || cam?.siren == true || stationType == 10
            || cam?.vehicleRole == .emergency || cam?.vehicleRole == .rescue
    }

    var title: String {
        if let c = denmCause { return "\(c.label) \(c.sublabel)".trimmingCharacters(in: .whitespaces) }
        switch spatPhase {
        case .red?: return "Traffic light: red"
        case .yellow?: return "Traffic light: yellow"
        case .green?: return "Traffic light: green"
        default: break
        }
        if stationType == 15, msgType == .cam { return "RSU" }
        if let v = speedMps, msgType == .cam { return String(format: "%.0f km/h", v * 3.6) }
        return msgType.label
    }
}

@Observable
final class Car2X {
    private(set) var stations: [UInt64: Station] = [:]
    private(set) var frames = 0
    private(set) var ownMac: String?
    @ObservationIgnored private var ownBefore: Set<String> = []   // the own car's earlier pseudonyms
    @ObservationIgnored private var reader = FrameReader()
    @ObservationIgnored private var pruned = Date()

    private static let keep: TimeInterval = 10 * 60

    func feed(_ data: Data, now: Date = Date()) {
        for f in reader.feed(data) { apply(f, now: now) }
        if now.timeIntervalSince(pruned) > 30 {
            pruned = now
            stations = stations.filter { now.timeIntervalSince($0.value.lastSeen) < Self.keep }
                .mapValues { var s = $0; s.expireHazard(at: now); return s }
        }
    }

    /// "aa:bb:cc:dd:ee:ff" from the logger's "v2x own" line.
    func own(_ mac: String) {
        let m = mac.lowercased()
        guard m != ownMac else { return }
        if let old = ownMac { ownBefore.insert(old) }
        ownMac = m
    }

    func isOwn(_ s: Station) -> Bool { s.mac == ownMac }

    /// What the map shows: everything with a position, without the own car's abandoned pseudonyms.
    var visible: [Station] {
        stations.values.filter { $0.latitude != nil && !ownBefore.contains($0.mac) }
    }

    func resetStream() { reader = FrameReader() }

    func clear() {
        stations.removeAll()
        frames = 0
        ownMac = nil
        ownBefore.removeAll()
        reader = FrameReader()
    }

    private func apply(_ f: Frame, now: Date) {
        frames += 1
        let d = f.decoded
        guard d.etherType == ItsG5Decoder.etherTypeItsG5, let id = d.stationId ?? f.transmitter else { return }
        let mac = f.payload.count >= 16 ? f.payload[10..<16].map { String(format: "%02x", $0) }.joined(separator: ":") : ""
        var s = stations[id] ?? Station(id: id, mac: mac, msgType: d.msgType, lastSeen: now)
        s.mac = mac
        s.lastSeen = now
        s.count += 1
        if d.msgType != .unknown, d.msgType.displayPriority >= s.msgType.displayPriority { s.msgType = d.msgType }
        if let v = d.stationType, v != 0 || s.stationType == nil { s.stationType = v }
        if let lat = d.latitude, let lon = d.longitude { s.latitude = lat; s.longitude = lon }
        if let v = d.altitudeM { s.altitudeM = v }
        if let v = d.headingDeg { s.headingDeg = v }
        if let v = d.speedMps { s.speedMps = v }
        if let v = d.secured { s.secured = v }
        if let v = d.spatPhase, v != .unknown { s.spatPhase = v }
        if let v = d.denmCause { s.denmCause = v }
        if let v = d.denmValidity { s.denmUntil = now.addingTimeInterval(Double(v)) }
        s.expireHazard(at: now)
        if var c = d.cam {
            // low-frequency and optional fields come only now and then: keep the last known
            let o = s.cam
            c.stationType = (c.stationType != 0 ? c.stationType : nil) ?? o?.stationType
            c.lengthM = c.lengthM ?? o?.lengthM
            c.widthM = c.widthM ?? o?.widthM
            c.control = c.control ?? o?.control
            c.lanePosition = c.lanePosition ?? o?.lanePosition
            c.steeringWheelDeg = c.steeringWheelDeg ?? o?.steeringWheelDeg
            c.latAccel = c.latAccel ?? o?.latAccel
            c.vertAccel = c.vertAccel ?? o?.vertAccel
            c.performanceClass = c.performanceClass ?? o?.performanceClass
            c.vehicleRole = c.vehicleRole ?? o?.vehicleRole
            c.lights = c.lights ?? o?.lights
            c.pathHistoryCount = c.pathHistoryCount ?? o?.pathHistoryCount
            c.lightBar = c.lightBar ?? o?.lightBar
            c.siren = c.siren ?? o?.siren
            s.cam = c
        }
        stations[id] = s
    }
}
