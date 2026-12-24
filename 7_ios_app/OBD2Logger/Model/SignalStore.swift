/* The newest value of every signal and its last 30 minutes. */
import Foundation

struct HistoryPoint: Identifiable, Equatable {
    let date: Date
    let value: Double
    let segment: Int          // goes up after a gap, so that a chart draws no line across it
    var id: Date { date }
}

struct SignalStore {
    private static let keep: TimeInterval = 30 * 60
    private static let gap: TimeInterval = 60     // longer without a value: stale, and a new chart segment

    private struct Sample: Codable { var value: Double; var date: Date }
    private var newest: [String: Sample] = [:]
    private var points: [String: [HistoryPoint]] = [:]
    private(set) var latestRound: Reading?
    private(set) var latestAt: Date?

    /// From `snapshot()`: the last known values with their dates, no history.
    init(snapshot: Data? = nil) {
        guard let data = snapshot, let saved = try? JSONDecoder().decode([String: Sample].self, from: data) else { return }
        newest = saved
        latestAt = saved.values.map(\.date).max()
    }

    func snapshot() -> Data? { try? JSONEncoder().encode(newest) }

    var names: [String] { Array(newest.keys) }
    var isEmpty: Bool { newest.isEmpty }
    subscript(name: String) -> Double? { newest[name]?.value }
    func date(of name: String) -> Date? { newest[name]?.date }
    func isStale(_ name: String, now: Date) -> Bool { date(of: name).map { now.timeIntervalSince($0) > Self.gap } ?? true }

    func history(_ name: String, now: Date) -> [HistoryPoint] {
        (points[name] ?? []).filter { now.timeIntervalSince($0.date) <= Self.keep }
    }

    mutating func add(_ r: Reading, at: Date) {
        latestRound = r
        latestAt = at
        for f in r.fields {
            newest[f.name] = Sample(value: f.value, date: at)
            var h = points[f.name, default: []]
            let segment = h.last.map { $0.segment + (at.timeIntervalSince($0.date) > Self.gap ? 1 : 0) } ?? 0
            h.append(HistoryPoint(date: at, value: f.value, segment: segment))
            if let first = h.first, at.timeIntervalSince(first.date) > Self.keep { h.removeAll { at.timeIntervalSince($0.date) > Self.keep } }
            points[f.name] = h
        }
    }
}
