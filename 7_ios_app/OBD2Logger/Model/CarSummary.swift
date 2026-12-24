/* What the daily screens say, without SwiftUI so that pc_check can test it. */
import Foundation

enum CarSummary {
    private static let flowing = 0.3        // kW: less is noise

    private static func kw(_ v: Double) -> String { "\(v.formatted(.number.precision(.fractionLength(1)))) kW" }
    private static func clock(_ d: Date) -> String { d.formatted(date: .omitted, time: .shortened) }

    // MARK: age

    static func age(_ date: Date?, now: Date) -> String {
        guard let date else { return "never" }
        let s = Int(now.timeIntervalSince(date))
        if s < 15 { return "now" }
        if s < 60 { return "\(s) s ago" }
        if s < 3600 { return "\(s / 60) min ago" }
        if s < 86400 { return "\(s / 3600) h ago" }
        return date.formatted(date: .abbreviated, time: .shortened)
    }

    // MARK: power and charging

    /// Plugged in as far as the app can tell: the logger records a charge, or power flows in while standing.
    static func isCharging(powerKw: Double?, chargeS: Int?, speed: Double?) -> Bool {
        (chargeS ?? -1) >= 0 || ((powerKw ?? 0) > flowing && (speed ?? 0) == 0)
    }

    /// Positive power goes into the battery.
    static func powerLine(kw p: Double?, chargeS: Int?, speed: Double?) -> (text: String, symbol: String)? {
        guard let p, abs(p) > flowing else { return nil }
        if p < 0 { return ("Using \(kw(-p))", "arrow.up.right") }
        if isCharging(powerKw: p, chargeS: chargeS, speed: speed) { return ("Charging \(kw(p))", "bolt.fill") }
        return ("Regenerating \(kw(p))", "arrow.uturn.down")
    }

    /// "about 1 h 20 min, at 17:45"
    static func chargeTime(minutes: Double?, now: Date) -> String? {
        guard let minutes, minutes >= 1 else { return nil }
        let m = Int(minutes.rounded())
        let length = m < 60 ? "\(m) min" : m % 60 == 0 ? "\(m / 60) h" : "\(m / 60) h \(m % 60) min"
        return "about \(length), at \(clock(now.addingTimeInterval(Double(m) * 60)))"
    }

    // MARK: the battery

    static func spreadMillivolts(max: Double?, min: Double?) -> Int? {
        guard let max, let min, max >= min else { return nil }
        return Int(((max - min) * 1000).rounded())
    }

    static func batteryLine(tempMin: Double?, tempMax: Double?, cellMax: Double?, cellMin: Double?) -> String? {
        var parts: [String] = []
        let t = [tempMin, tempMax].compactMap { $0 }.map { $0.formatted(.number.precision(.fractionLength(0))) }
        if !t.isEmpty { parts.append(t.joined(separator: " to ") + " °C") }
        if let mv = spreadMillivolts(max: cellMax, min: cellMin) { parts.append("cell spread \(mv) mV") }
        return parts.isEmpty ? nil : parts.joined(separator: " · ")
    }

    // MARK: the session line

    enum Tone: Equatable { case recording, neutral, parked }

    struct SessionNote: Equatable {
        let text: String
        let symbol: String
        let tone: Tone
    }

    /// Is a trip or charge being recorded right now? nil: the logger is in a state the app shows by its name.
    static func session(ready: Bool, status: LoggerStatus?, statusAt: Date?) -> SessionNote? {
        guard ready, let s = status, let at = statusAt else {
            return SessionNote(text: "Not connected. The logger records trips on its own; they show up here on the next connect.", symbol: "car.side", tone: .neutral)
        }
        func since(_ secs: Int) -> String { clock(at.addingTimeInterval(-Double(secs))) }
        if let c = s.charge_s, c >= 0 { return SessionNote(text: "Charge being recorded since \(since(c))", symbol: "bolt.car", tone: .recording) }
        if let t = s.trip_s, t >= 0 { return SessionNote(text: "Trip being recorded since \(since(t))", symbol: "car.side.fill", tone: .recording) }
        switch s.loggerState {
        case .active, .usb: return SessionNote(text: "No trip running. One starts as soon as the car moves.", symbol: "car.side", tone: .neutral)
        case .sleep, .setup: return SessionNote(text: "Car off: the trip is closed. Switching on starts reading again.", symbol: "moon.zzz", tone: .parked)
        default: return nil
        }
    }

    // MARK: trips

    /// The list's sections: newest month first, the undated ones (nil) last. `summaries` come newest first.
    static func sections(_ summaries: [Summary], calendar: Calendar) -> [(month: Date?, items: [Summary])] {
        var result: [(month: Date?, items: [Summary])] = []
        for s in summaries {
            let month = s.started.flatMap { calendar.dateInterval(of: .month, for: $0)?.start }
            if let i = result.firstIndex(where: { $0.month == month }) { result[i].items.append(s) }
            else { result.append((month, [s])) }
        }
        return result.sorted { ($0.month ?? .distantPast) > ($1.month ?? .distantPast) }
    }

    // MARK: values

    static func missText(_ r: MissReason) -> String {
        let why: String
        switch r.cause {
        case .noAnswer: why = "No answer"
        case .refused: why = "Not known to the control unit"
        case .txfail: why = "Could not be asked"
        }
        return r.dropped ? why + ", given up until the logger restarts" : why
    }
}
