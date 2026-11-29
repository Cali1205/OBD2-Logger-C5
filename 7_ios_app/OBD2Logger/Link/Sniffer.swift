/* One sniffer session in the app. The logger's frame stream comes in line by line; it is decoded in batches a few
 * times a second (so the list does not redraw for every frame) and written to a candump file in Documents/Sniffs,
 * which the Files app shows and the WLAN sniffer's panel (sniff.html, "Open files") can read back.
 * Everything runs on the main queue, like the Bluetooth callbacks that feed it. */
import Foundation
import Observation

@Observable
final class Sniffer {
    enum State: Equatable { case off, starting, listening, stopping }

    private(set) var state: State = .off
    private(set) var decoder = SniffDecoder()
    private(set) var frames = 0
    private(set) var rate = 0.0                      // frames per second, over the last few seconds
    private(set) var lost = 0                        // frames the logger could not pass on
    private(set) var raw: [SniffFrame] = []          // the newest frames
    private(set) var recording: URL?                 // the file being written, or the one opened
    private(set) var endReason: String?
    private(set) var started: Date?
    private(set) var names: [String: String]         // "ecu:<id>" and "did:<req>:<did>" -> label, as in the panel
    private(set) var recordings: [URL] = []

    @ObservationIgnored private var pending: [SniffFrame] = []
    @ObservationIgnored private var file: FileHandle?
    @ObservationIgnored private var flushQueued = false
    @ObservationIgnored private var lastFlush = Date.distantPast
    @ObservationIgnored private var offset: TimeInterval?          // phone clock minus logger clock
    @ObservationIgnored private var counted: [(at: Date, frames: Int)] = []
    @ObservationIgnored private var marks = 0
    private let rawKeep = 400

    var running: Bool { state != .off }

    init() {
        names = UserDefaults.standard.dictionary(forKey: "sniff-names") as? [String: String] ?? [:]
        refreshRecordings()
    }

    // MARK: session

    func begin() {
        guard state == .off else { return }
        decoder = SniffDecoder()
        frames = 0; rate = 0; lost = 0; raw = []; pending = []; counted = []; marks = 0
        offset = nil; endReason = nil; started = Date()
        state = .starting
        let f = DateFormatter()
        f.dateFormat = "yyyy-MM-dd-HHmmss"
        f.locale = Locale(identifier: "en_US_POSIX")
        let url = Self.folder.appendingPathComponent("sniff-\(f.string(from: Date())).log")
        try? FileManager.default.createDirectory(at: Self.folder, withIntermediateDirectories: true)
        _ = FileManager.default.createFile(atPath: url.path, contents: nil)
        file = try? FileHandle(forWritingTo: url)
        recording = url
        refreshRecordings()
    }

    /// The logger reports that it listens.
    func confirm() {
        if state == .off { begin() }                 // the app came back to a session that was already running
        if state == .starting { state = .listening }
    }

    func stopping() { if state != .off { state = .stopping } }

    func end(reason: String?) {
        guard state != .off else { return }
        flush()
        try? file?.close()
        file = nil
        state = .off
        endReason = reason
        refreshRecordings()
    }

    func lostFrames(_ n: Int) { lost = n }

    /// One "c <t> <id>#<data>" line from the logger.
    func ingest(_ line: String) {
        guard let f = SniffFrame.parse(logger: line) else { return }
        if state == .off { begin() }
        if state == .starting { state = .listening }
        let now = Date()
        let o = now.timeIntervalSince1970 - f.t
        if offset == nil {
            offset = o
            // the panel's way of keeping wall-clock time in the file
            append(note: "#clock " + Self.iso(now.addingTimeInterval(-0.05)), t: f.t)
        } else if o < offset! { offset = o }         // the quickest delivery is the best estimate
        pending.append(f)
        if pending.count >= 300 || now.timeIntervalSince(lastFlush) > 0.3 { flush() }
        else if !flushQueued {
            flushQueued = true
            DispatchQueue.main.asyncAfter(deadline: .now() + 0.3) { [weak self] in
                self?.flushQueued = false
                self?.flush()
            }
        }
    }

    /// A note at the current moment, in the list and in the file.
    func note(_ text: String) {
        let clean = String(text.map { $0.isNewline ? " " : $0 }).trimmingCharacters(in: .whitespaces)
        guard running, !clean.isEmpty else { return }
        flush()
        let t = offset.map { Date().timeIntervalSince1970 - $0 } ?? decoder.lastT
        append(note: clean, t: max(t, decoder.lastT))
    }

    func mark() { marks += 1; note("— mark \(marks) —") }

    private func append(note text: String, t: Double) {
        decoder.note(t: t, text: text)
        write("(\(UDS.time(t))) note \(text)\n")
    }

    private func flush() {
        guard !pending.isEmpty else { return }
        let batch = pending
        pending = []
        write(batch.map(\.candump).joined(separator: "\n") + "\n")
        for f in batch { decoder.frame(f) }
        frames += batch.count
        raw.append(contentsOf: batch.suffix(rawKeep))
        if raw.count > rawKeep { raw.removeFirst(raw.count - rawKeep) }
        let now = Date()
        counted.append((now, batch.count))
        counted.removeAll { now.timeIntervalSince($0.at) > 3 }
        let span = max(1, now.timeIntervalSince(counted.first?.at ?? now))
        rate = Double(counted.reduce(0) { $0 + $1.frames }) / span
        lastFlush = now
    }

    private func write(_ s: String) {
        try? file?.write(contentsOf: Data(s.utf8))
    }

    // MARK: recordings

    static var folder: URL {
        FileManager.default.urls(for: .documentDirectory, in: .userDomainMask)[0].appendingPathComponent("Sniffs", isDirectory: true)
    }

    func refreshRecordings() {
        let files = (try? FileManager.default.contentsOfDirectory(at: Self.folder, includingPropertiesForKeys: [.contentModificationDateKey])) ?? []
        recordings = files.filter { $0.pathExtension == "log" }.sorted { $0.lastPathComponent > $1.lastPathComponent }
    }

    /// Shows a recording from earlier; only while not sniffing.
    func open(_ url: URL) {
        guard state == .off, let text = try? String(contentsOf: url, encoding: .utf8) else { return }
        var d = SniffDecoder()
        var frameLines: [SniffFrame] = []
        for line in text.split(whereSeparator: \.isNewline) {
            let s = String(line)
            d.line(s)
            if s.hasPrefix("("), let r = s.range(of: ") can0 "), let t = Double(s[s.index(after: s.startIndex)..<r.lowerBound]),
               let f = SniffFrame.frame(t: t, body: s[r.upperBound...]) {
                frameLines.append(f)
            }
        }
        decoder = d
        frames = frameLines.count
        raw = Array(frameLines.suffix(rawKeep))
        rate = 0; lost = 0; endReason = nil; started = nil
        recording = url
    }

    func delete(_ url: URL) {
        guard url != recording || state == .off else { return }
        try? FileManager.default.removeItem(at: url)
        if url == recording { recording = nil; decoder = SniffDecoder(); frames = 0; raw = [] }
        refreshRecordings()
    }

    static func size(_ url: URL) -> Int { (try? url.resourceValues(forKeys: [.fileSizeKey]).fileSize) ?? 0 }

    // MARK: names and times

    func ecuName(_ id: UInt32?, ext: Bool) -> String {
        guard let id else { return "?" }
        return names["ecu:\(id)"] ?? UDS.ecuNames[id] ?? UDS.hexId(id, ext: ext)
    }

    func didName(req: UInt32?, did: UInt16) -> String {
        guard let req else { return UDS.didNames[did] ?? "" }
        return names["did:\(req):\(did)"] ?? UDS.didNames[did] ?? ""
    }

    func setName(_ key: String, _ value: String) {
        let v = value.trimmingCharacters(in: .whitespaces)
        names[key] = v.isEmpty ? nil : v
        UserDefaults.standard.set(names, forKey: "sniff-names")
    }

    /// Wall-clock time of a moment on the logger's clock, when known.
    func date(_ t: Double) -> Date? { decoder.clock.map { $0.date.addingTimeInterval(t - $0.t) } }

    func timeText(_ t: Double) -> String {
        guard let d = date(t) else { return String(format: "%.3f s", t) }
        let f = DateFormatter()
        f.dateFormat = "HH:mm:ss.SSS"
        return f.string(from: d)
    }

    /// The flow as text, with notes as headings: for a message or a forum post.
    func transcript() -> String {
        var out: [String] = []
        for r in decoder.rows {
            if r.kind == .note { out.append("\n### \(timeText(r.t))  \(r.text)"); continue }
            var line = "\(timeText(r.t))  \(ecuName(r.req ?? r.rid, ext: r.ext))  \(r.text)"
            if let d = r.did { let n = didName(req: r.req, did: d); if !n.isEmpty { line += " (\(n))" } }
            line += "\n    → \(UDS.hex(r.q))"
            if let a = r.a {
                if r.isNegative, a.count > 2 { line += "\n    ← NRC \(UDS.hex2(a[2])) \(UDS.nrc[a[2]] ?? "")" }
                else {
                    let shown = r.shownAnswer ?? a, text = UDS.ascii(shown)
                    line += "\n    ← \(UDS.hex(shown))" + (text.isEmpty ? "" : "  “\(text)”")
                }
                if let ms = r.latencyMs { line += "  (\(ms) ms)" }
            } else {
                line += "\n    ← " + (r.pending > 0 ? "pending" : "no answer")
            }
            out.append(line)
        }
        return out.joined(separator: "\n") + "\n"
    }

    private static func iso(_ d: Date) -> String {
        let f = ISO8601DateFormatter()
        f.formatOptions = [.withInternetDateTime, .withFractionalSeconds]
        return f.string(from: d)
    }
}
