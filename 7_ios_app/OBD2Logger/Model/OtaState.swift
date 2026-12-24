/* Where a firmware update stands. The pacing itself is OtaPacer. */
import Foundation

enum OtaState: Equatable {
    case idle, preparing
    case sending(done: Int, total: Int)
    case verifying                    // every byte acknowledged, the logger checks the image
    case installed(version: String)
    case failed(String)
    case cancelled

    var busy: Bool {
        switch self {
        case .preparing, .sending, .verifying: true
        default: false
        }
    }

    var progress: Double? {
        switch self {
        case .preparing: 0
        case .sending(let done, let total): total > 0 ? Double(done) / Double(total) : 0
        case .verifying, .installed: 1
        default: nil
        }
    }
}

enum FirmwareImage {
    /// An ESP32 app image starts with 0xE9; anything else is not firmware.
    static func isValid(_ data: Data) -> Bool { data.count > 1024 && data.first == 0xE9 }

    enum Relation: Equatable { case unknown, same, newer, older, otherBuild }

    /// How an offered version relates to the installed one. Versions look like "1.2.0+abc1234";
    /// one that cannot be compared counts as newer, as it is not known to be older.
    static func relation(installed: String?, offered: String) -> Relation {
        guard let installed else { return .unknown }
        if installed == offered { return .same }
        func numbers(_ v: String) -> [Int]? {
            let parts = v.prefix { $0 != "+" }.split(separator: ".")
            let n = parts.compactMap { Int($0) }
            return n.count == 3 && parts.count == 3 ? n : nil
        }
        guard let a = numbers(installed), let b = numbers(offered) else { return .newer }
        if a == b { return .otherBuild }
        return b.lexicographicallyPrecedes(a) ? .older : .newer
    }
}
