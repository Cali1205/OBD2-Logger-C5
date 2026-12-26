import Foundation
import SwiftUI

enum Format {
    static func value(_ v: Double?, decimals: Int) -> String {
        guard let v else { return "–" }
        return v.formatted(.number.precision(.fractionLength(max(0, min(decimals, 6)))))
    }

    static func signal(_ name: String, _ v: Double?) -> String {
        let s = Signals.info(name)
        let text = value(v, decimals: s.decimals)
        return s.unit.isEmpty || v == nil ? text : "\(text) \(s.unit)"
    }

    static func duration(_ seconds: Int) -> String {
        if seconds < 60 { return "\(seconds) s" }
        if seconds < 3600 { return "\(seconds / 60) min" }
        return "\(seconds / 3600) h \(seconds % 3600 / 60) min"
    }

    static func state(_ s: LoggerState) -> (String, Color, String) {
        switch s {
        case .active: return ("Reading the car", .green, "dot.radiowaves.left.and.right")
        case .quiet: return ("Not asking the car, it may be locked", .orange, "pause.circle")
        case .setup: return ("Waiting for the app", .teal, "iphone.radiowaves.left.and.right")
        case .sleep: return ("About to sleep", .indigo, "moon.zzz")
        case .bench: return ("On USB, no car on the bus", .yellow, "wrench.and.screwdriver")
        case .usb: return ("Reading the car, powered by USB", .green, "cable.connector")
        case .boot: return ("Starting", .gray, "power")
        case .sniff: return ("Listening to another tester", .blue, "ear")
        case .unknown(let raw): return (raw, .gray, "questionmark.circle")
        }
    }
}
