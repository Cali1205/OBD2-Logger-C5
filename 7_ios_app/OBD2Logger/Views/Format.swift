import Foundation
import SwiftUI

enum Format {
    static func value(_ v: Double?, decimals: Int) -> String {
        guard let v else { return "–" }
        return v.formatted(.number.precision(.fractionLength(max(0, min(decimals, 6)))).locale(Locale(identifier: "de_DE")))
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

    static func state(_ s: String) -> (String, Color, String) {
        switch s {
        case "active": return ("Liest das Auto", .green, "dot.radiowaves.left.and.right")
        case "quiet": return ("Lässt den Bus in Ruhe", .orange, "pause.circle")
        case "setup": return ("Wartet auf die App", .teal, "iphone.radiowaves.left.and.right")
        case "sleep": return ("Schläft gleich ein", .indigo, "moon.zzz")
        case "bench": return ("Am USB, kein Auto am Bus", .yellow, "wrench.and.screwdriver")
        case "usb": return ("Liest das Auto, Strom vom USB", .green, "cable.connector")
        case "boot": return ("Startet", .gray, "power")
        default: return (s, .gray, "questionmark.circle")
        }
    }
}
