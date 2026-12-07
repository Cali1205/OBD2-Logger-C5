/* The logger's text protocol (PROTOCOL.md), free of CoreBluetooth so it builds and is tested anywhere. */
import Foundation

/// Notifications arrive in MTU-sized pieces; messages end with a newline.
struct LineAssembler {
    private var buffer = Data()
    private let limit = 64 * 1024

    mutating func feed(_ chunk: Data) -> [String] {
        buffer.append(chunk)
        var lines: [String] = []
        while let nl = buffer.firstIndex(of: 0x0A) {
            let raw = buffer[buffer.startIndex..<nl]
            buffer.removeSubrange(buffer.startIndex...nl)
            var line = String(decoding: raw, as: UTF8.self)
            if line.hasSuffix("\r") { line.removeLast() }
            if !line.isEmpty { lines.append(line) }
        }
        if buffer.count > limit { buffer.removeAll() }      // a peer that never sends a newline
        return lines
    }

    mutating func reset() { buffer.removeAll() }
}

struct LoggerStatus: Codable, Equatable {
    var state: String
    var vbat: Double
    var pending: Bool
    var wifi: String
    var upload_s: Int
    var jolt_s: Int?          // seconds since jolt last took a live point; older firmware leaves it out
    var uptime_s: Int
    var rounds: Int
    var fw: String
    var heap: Int
    var pairing: Bool
    var vehicle: String
    var card: Bool?           // false: no microSD, nothing is stored and settings live in NVS; older firmware leaves it out
    var trip_s: Int?          // seconds the running trip has lasted, -1: none; older firmware leaves it out
    var charge_s: Int?        // the same for a charge
    var wifi_err: String?     // why the last WiFi attempt failed, "" after a success
    var store: String?        // where rounds wait for the upload: "card", "flash" (packed, survives power loss), "ram" (minutes)
}

/// A trip or a charge the logger closed.
struct Summary: Identifiable {
    enum Kind: String { case trip, charge }
    let id = UUID()
    let kind: Kind
    let received: Date       // when it ended
    let reading: Reading

    /// "trip|charge <start_ms> <fields>": sent as it ends (now), or replayed later with "ago_s" = seconds since its start.
    init?(line: String, now: Date) {
        guard let sp = line.firstIndex(of: " "), let kind = Kind(rawValue: String(line[..<sp])),
              var r = LoggerMessage.reading(String(line[line.index(after: sp)...])) else { return nil }
        let ago = r["ago_s"]
        r.fields.removeAll { $0.name == "ago_s" }
        self.kind = kind
        reading = r
        received = ago.map { now.addingTimeInterval(-$0 + (r["duration_s"] ?? 0)) } ?? now
    }

    func same(as other: Summary) -> Bool { kind == other.kind && reading == other.reading }
}

/// One read round, or the summary of a trip or a charge.
struct Reading: Equatable {
    var deviceMs: Int64
    var fields: [(name: String, value: Double)]

    subscript(name: String) -> Double? { fields.first { $0.name == name }?.value }

    static func == (a: Reading, b: Reading) -> Bool {
        a.deviceMs == b.deviceMs && a.fields.count == b.fields.count
            && zip(a.fields, b.fields).allSatisfy { $0.name == $1.name && $0.value == $1.value }
    }
}

enum ConfigType: String { case str, int, real }

struct ConfigMeta: Equatable {
    var key: String
    var type: ConfigType
    var min: Double
    var max: Double
    var secret: Bool

    /// nil if the value is acceptable, else a reason in German.
    func problem(with value: String) -> String? {
        switch type {
        case .str:
            if value.contains(where: { $0.isNewline || $0 == "\t" }) { return "no line breaks" }
            if min >= 1 && value.isEmpty { return "must not be empty" }
            if Double(value.utf8.count) > max { return "at most \(Int(max)) characters" }
            return nil
        case .int, .real:
            let v: Double?
            if type == .int {
                let t = value.lowercased()
                v = t.hasPrefix("0x") ? Int(t.dropFirst(2), radix: 16).map(Double.init) : Int(t).map(Double.init)
            } else {
                v = Double(value.replacingOccurrences(of: ",", with: "."))
            }
            guard let v else { return type == .int ? "whole number" : "number" }
            if v < min || v > max { return "allowed \(fmt(min)) to \(fmt(max))" }
            return nil
        }
    }

    private func fmt(_ d: Double) -> String { d == d.rounded() ? String(Int(d)) : String(d) }
}

/// A network the logger sees, from "wifi <rssi> <channel> <security> <ssid>".
struct WifiNetwork: Identifiable, Equatable {
    let ssid: String
    var rssi: Int
    var channel: Int
    var security: String
    var id: String { ssid }
}

enum LoggerMessage: Equatable {
    case hello(firmware: String, name: String)
    case status(LoggerStatus)
    case live(Reading)
    case trip(Reading)
    case charge(Reading)
    case meta(ConfigMeta)
    case cfg(key: String, value: String)
    case cfgEnd(saved: Bool)
    case ok(String)
    case err(String)
    case otaAt(Int)
    case miss([String: String])  // value → none | refused | txfail, "-dropped" once the logger stops asking
    case sniffLost(Int)          // frames the logger could not pass on so far
    case sniffOff(String)        // sniffing ended without the app asking; the reason
    case wifi(WifiNetwork)
    case wifiEnd
    case unknown(String)

    static func parse(_ line: String) -> LoggerMessage {
        let (word, rest) = split(line)
        switch word {
        case "hello":
            let (fw, name) = split(rest)
            return .hello(firmware: fw, name: name)
        case "status":
            guard let data = rest.data(using: .utf8),
                  let s = try? JSONDecoder().decode(LoggerStatus.self, from: data) else { return .unknown(line) }
            return .status(s)
        case "live", "trip", "charge":
            guard let r = reading(rest) else { return .unknown(line) }
            return word == "live" ? .live(r) : word == "trip" ? .trip(r) : .charge(r)
        case "meta":
            let p = rest.split(separator: " ").map(String.init)
            guard p.count == 5, let t = ConfigType(rawValue: p[1]), let lo = Double(p[2]), let hi = Double(p[3]) else { return .unknown(line) }
            return .meta(ConfigMeta(key: p[0], type: t, min: lo, max: hi, secret: p[4] == "1"))
        case "cfg":
            guard let eq = rest.firstIndex(of: "=") else { return .unknown(line) }
            return .cfg(key: String(rest[..<eq]), value: String(rest[rest.index(after: eq)...]))
        case "cfg-end":
            return .cfgEnd(saved: rest != "unsaved")
        case "ota":
            let (sub, n) = split(rest)
            if sub == "at", let v = Int(n) { return .otaAt(v) }
            return .unknown(line)
        case "sniff":
            let (sub, arg) = split(rest)
            if sub == "lost", let n = Int(arg) { return .sniffLost(n) }
            if sub == "off" { return .sniffOff(arg) }
            return .unknown(line)
        case "miss":
            var m: [String: String] = [:]
            for part in split(rest).1.split(separator: ",") {
                if let eq = part.firstIndex(of: "=") { m[String(part[..<eq])] = String(part[part.index(after: eq)...]) }
            }
            return .miss(m)
        case "wifi":
            let p = rest.split(separator: " ", maxSplits: 3).map(String.init)   // the name may contain spaces
            guard p.count == 4, let rssi = Int(p[0]), let ch = Int(p[1]) else { return .unknown(line) }
            return .wifi(WifiNetwork(ssid: p[3], rssi: rssi, channel: ch, security: p[2]))
        case "wifi-end": return .wifiEnd
        case "ok": return .ok(rest)
        case "err": return .err(rest)
        default: return .unknown(line)
        }
    }

    /// "5321000 a=1,b=-2.5,c=1200i"
    static func reading(_ s: String) -> Reading? {
        let (ms, list) = split(s)
        guard let dev = Int64(ms) else { return nil }
        var fields: [(name: String, value: Double)] = []
        for part in list.split(separator: ",") {
            guard let eq = part.firstIndex(of: "=") else { continue }
            var num = part[part.index(after: eq)...]
            if num.hasSuffix("i") { num = num.dropLast() }
            if let v = Double(num) { fields.append((String(part[..<eq]), v)) }
        }
        return Reading(deviceMs: dev, fields: fields)
    }

    private static func split(_ s: String) -> (String, String) {
        guard let sp = s.firstIndex(of: " ") else { return (s, "") }
        return (String(s[..<sp]), String(s[s.index(after: sp)...]))
    }
}

/// Pacing of a firmware upload: never more than `window` bytes beyond the logger's last acknowledgement.
struct OtaPacer {
    let image: Data
    let window: Int
    private(set) var sent = 0
    private(set) var acked = 0

    init(image: Data, window: Int) { self.image = image; self.window = window }

    var done: Bool { acked >= image.count }
    var progress: Double { image.isEmpty ? 0 : Double(acked) / Double(image.count) }

    mutating func acknowledge(_ n: Int) { acked = Swift.max(acked, Swift.min(n, image.count)) }

    /// The next piece to write, or nil while the window is full or everything is out.
    mutating func next(maxChunk: Int) -> Data? {
        guard sent < image.count, maxChunk > 0 else { return nil }
        let room = acked + window - sent
        guard room > 0 else { return nil }
        let n = Swift.min(maxChunk, room, image.count - sent)
        defer { sent += n }
        return image.subdata(in: image.startIndex + sent ..< image.startIndex + sent + n)
    }
}
