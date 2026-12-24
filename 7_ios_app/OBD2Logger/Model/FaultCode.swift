/* Stored fault codes of the control units, as the logger's `dtc` command reports them. Nothing is cleared. */
import Foundation

/// Where reading the fault codes stands.
enum FaultScan: Equatable {
    case idle, running
    case done(Date)
    case failed(String)
}

struct FaultCode: Equatable {
    let raw: UInt32          // the two bytes of the code, then the failure type
    let status: UInt8        // ISO 14229 status bits

    init?(_ code: String, status: String) {
        guard code.count == 6, status.count == 2, (code + status).allSatisfy(\.isHexDigit),
              let raw = UInt32(code, radix: 16), let bits = UInt8(status, radix: 16) else { return nil }
        self.raw = raw
        self.status = bits
    }

    /// "P0A1F-00": two bits pick the letter, two the first digit, then three hex digits and the failure type.
    var text: String {
        let letter = ["P", "C", "B", "U"][Int(raw >> 22 & 3)]
        return letter + String(format: "%X%03X-%02X", raw >> 20 & 3, raw >> 8 & 0xFFF, raw & 0xFF)
    }

    var activeNow: Bool { status & 0x01 != 0 }
    var pending: Bool { status & 0x04 != 0 }
    var confirmed: Bool { status & 0x08 != 0 }
    var warningLamp: Bool { status & 0x80 != 0 }

    var statusText: String {
        var words = [activeNow ? "active now" : "sporadic, not active now"]
        if pending { words.append("pending") }
        if confirmed { words.append("confirmed") }
        if warningLamp { words.append("warning lamp") }
        return words.joined(separator: ", ")
    }

    /// Active ones first.
    static func before(_ a: FaultCode, _ b: FaultCode) -> Bool {
        a.activeNow != b.activeNow ? a.activeNow : a.raw < b.raw
    }
}

/// One control unit's answer.
struct FaultUnit: Identifiable, Equatable {
    enum Answer: Equatable { case stored(Int), silent, refused }
    let ecu: String
    let answer: Answer
    var codes: [FaultCode] = []
    var id: String { ecu }

    var note: String? {
        switch answer {
        case .silent: "No answer"
        case .refused: "Refused to tell"
        case .stored(0): "No stored fault codes"
        case .stored(let n): codes.count < n ? "\(codes.count) of \(n) codes arrived" : nil
        }
    }

    static func report(_ units: [FaultUnit], at date: Date?) -> String {
        var lines = ["Fault codes" + (date.map { ", read \($0.formatted(date: .abbreviated, time: .shortened))" } ?? " (incomplete)")]
        for u in units {
            lines.append("")
            lines.append(u.ecu)
            lines += u.codes.map { "  \($0.text)  \($0.statusText)" }
            if let note = u.note { lines.append("  \(note)") }
        }
        return lines.joined(separator: "\n")
    }
}
