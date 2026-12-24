/* Typed forms of the strings in the protocol. */
import Foundation

/// `status.state`, see PROTOCOL.md.
enum LoggerState: Equatable {
    case boot, setup, active, quiet, sleep, bench, usb, sniff
    case unknown(String)

    init(_ s: String) {
        switch s {
        case "boot": self = .boot
        case "setup": self = .setup
        case "active": self = .active
        case "quiet": self = .quiet
        case "sleep": self = .sleep
        case "bench": self = .bench
        case "usb": self = .usb
        case "sniff": self = .sniff
        default: self = .unknown(s)
        }
    }
}

extension LoggerStatus {
    var loggerState: LoggerState { LoggerState(state) }
}

/// Why the logger got no answer for a value; `dropped` once it stops asking until its next start.
struct MissReason: Equatable {
    enum Cause: String { case noAnswer = "none", refused, txfail }
    var cause: Cause
    var dropped = false
    var text: String { cause.rawValue + (dropped ? "-dropped" : "") }
}

extension MissReason {
    init?(_ s: String) {
        let dropped = s.hasSuffix("-dropped")
        guard let cause = Cause(rawValue: String(s.dropLast(dropped ? 8 : 0))) else { return nil }
        self.init(cause: cause, dropped: dropped)
    }
}

/// The logger's answer to one "set" or to "save".
struct ConfigReply: Equatable {
    var key: String?          // nil: the answer to "save"
    var ok: Bool
    var reason = ""
}

extension ConfigReply {
    /// "set <key> [reason]" or "save [reason]", the text after ok/err; nil for anything else.
    init?(_ text: String, ok: Bool) {
        let p = text.split(separator: " ", maxSplits: 2).map(String.init)
        switch p.first {
        case "set" where p.count > 1: self.init(key: p[1], ok: ok, reason: p.count > 2 ? p[2] : "")
        case "save": self.init(key: nil, ok: ok, reason: p.dropFirst().joined(separator: " "))
        default: return nil
        }
    }
}
