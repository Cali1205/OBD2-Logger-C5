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
}
