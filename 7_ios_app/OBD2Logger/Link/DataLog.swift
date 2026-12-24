import Foundation

/// Every line the logger sends, as it came, one file per day in Documents/Logs (the Files app shows it).
/// It is what the app saw, for working on the app without the card. Settings lines stay out: they carry passwords.
final class DataLog {
    static var folder: URL {
        FileManager.default.urls(for: .documentDirectory, in: .userDomainMask)[0].appendingPathComponent("Logs", isDirectory: true)
    }
    static let keepDays = 60

    private let folder: URL
    private var file: FileHandle?
    private var day = ""
    private let stamp: DateFormatter = {
        let f = DateFormatter()
        f.locale = Locale(identifier: "en_US_POSIX")
        f.dateFormat = "yyyy-MM-dd'T'HH:mm:ss.SSSZ"
        return f
    }()

    init(folder: URL = DataLog.folder, now: Date = Date()) {
        self.folder = folder
        let cutoff = String(stamp.string(from: now.addingTimeInterval(-Double(Self.keepDays) * 86400)).prefix(10))
        for url in files where url.lastPathComponent < cutoff { try? FileManager.default.removeItem(at: url) }
    }

    var files: [URL] {
        let all = (try? FileManager.default.contentsOfDirectory(at: folder, includingPropertiesForKeys: nil)) ?? []
        return all.filter { $0.pathExtension == "log" }.sorted { $0.lastPathComponent > $1.lastPathComponent }
    }

    func record(_ line: String, at now: Date = Date()) {
        if line.hasPrefix("cfg ") || line.hasPrefix("meta ") { return }
        let t = stamp.string(from: now)
        let d = String(t.prefix(10))
        if d != day {
            try? file?.close()
            try? FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
            let url = folder.appendingPathComponent("\(d).log")
            if !FileManager.default.fileExists(atPath: url.path) { _ = FileManager.default.createFile(atPath: url.path, contents: nil) }
            file = try? FileHandle(forWritingTo: url)
            _ = try? file?.seekToEnd()
            day = d
        }
        try? file?.write(contentsOf: Data("\(t) \(line)\n".utf8))
    }

    // MARK: trips and charges, kept across launches

    static var summaryFile: URL {
        FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0].appendingPathComponent("summaries.txt")
    }

    static var snapshotFile: URL { summaryFile.deletingLastPathComponent().appendingPathComponent("signals.json") }

    /// One "<arrival, seconds since 1970> <line as received>" per summary; the arrival time rebuilds its date,
    /// 0 marks a replay the logger could not date. In the order they came.
    static func loadSummaries(from url: URL = summaryFile) -> [Summary] {
        rows(url).compactMap(summary)
    }

    private static func rows(_ url: URL) -> [Substring] {
        (try? String(contentsOf: url, encoding: .utf8))?.split(whereSeparator: \.isNewline) ?? []
    }

    private static func summary(_ row: Substring) -> Summary? {
        guard let sp = row.firstIndex(of: " "), let t = Double(row[..<sp]) else { return nil }
        return Summary(line: String(row[row.index(after: sp)...]), now: Date(timeIntervalSince1970: t), fresh: t > 0)
    }

    private static func row(_ line: String, _ arrived: Date?) -> String { "\(arrived?.timeIntervalSince1970 ?? 0) \(line)\n" }

    static func keep(_ line: String, arrived: Date?, in url: URL = summaryFile) {
        try? FileManager.default.createDirectory(at: url.deletingLastPathComponent(), withIntermediateDirectories: true)
        if !FileManager.default.fileExists(atPath: url.path) { _ = FileManager.default.createFile(atPath: url.path, contents: nil) }
        guard let h = try? FileHandle(forWritingTo: url) else { return }
        _ = try? h.seekToEnd()
        try? h.write(contentsOf: Data(row(line, arrived).utf8))
        try? h.close()
    }

    /// Rewrites the file with this line in place of what was kept of the same trip or charge.
    static func replace(_ s: Summary, line: String, arrived: Date, in url: URL = summaryFile) {
        guard let kept = try? String(contentsOf: url, encoding: .utf8) else { return }   // unreadable now: never write over it
        let others = kept.split(whereSeparator: \.isNewline).filter { summary($0)?.same(as: s) != true }
        let text = others.map { "\($0)\n" }.joined() + row(line, arrived)
        try? Data(text.utf8).write(to: url, options: .atomic)
    }
}
