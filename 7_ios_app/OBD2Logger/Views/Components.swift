/* Views shared by the screens. */
import Observation
import SwiftUI

/// Ticks every few seconds, so that ages and staleness show up without new data. A view subscribes by reading `now`.
/// Not a TimelineView: that would leave an empty list row where there is no banner.
@Observable
final class Clock {
    static let shared = Clock()
    private var ticks = 0

    var now: Date { _ = ticks; return Date() }

    private init() {
        Timer.scheduledTimer(withTimeInterval: 5, repeats: true) { [weak self] _ in self?.ticks += 1 }
    }
}

/// One line at the top of every tab: is the logger there, and if not, why.
struct ConnectionBanner: View {
    @Environment(LoggerLink.self) private var link

    var body: some View {
        if let m = message {
            HStack(spacing: 8) {
                if link.phase == .connecting || link.phase == .pairing {
                    ProgressView().controlSize(.small)
                } else {
                    Image(systemName: m.symbol).accessibilityHidden(true)
                }
                Text(m.text).font(.footnote)
                Spacer(minLength: 0)
            }
            .padding(.horizontal, 12).padding(.vertical, 8)
            .background(m.color.opacity(0.15), in: RoundedRectangle(cornerRadius: 10))
            .foregroundStyle(m.color)
            .accessibilityElement(children: .combine)
        }
    }

    private var message: (text: String, color: Color, symbol: String)? {
        let now = Clock.shared.now
        switch link.phase {
        case .ready:
            let state = link.session.status?.loggerState
            if link.session.signals.latestRound != nil, let at = link.session.signals.latestAt, now.timeIntervalSince(at) > 30, state == .active || state == .usb {
                return ("No values for \(Int(now.timeIntervalSince(at))) s", .orange, "clock")
            }
            return nil
        case .connecting: return ("Waiting for the logger. It can be reached while the car is on or charging.", .secondary, "")
        case .pairing: return ("Connecting …", .secondary, "")
        case .bluetoothOff: return ("Bluetooth is off. Turn it on in Control Center.", .red, "exclamationmark.triangle")
        case .unauthorized: return ("Allow Bluetooth for the app in Settings", .red, "exclamationmark.triangle")
        case .failed(let why): return (why, .red, "exclamationmark.triangle")
        case .idle, .scanning: return ("Not connected", .secondary, "antenna.radiowaves.left.and.right.slash")
        }
    }
}

/// How old a value is; keeps itself up to date.
struct AgeText: View {
    private let date: Date?

    init(_ date: Date?) { self.date = date }

    var body: some View {
        Text(CarSummary.age(date, now: Clock.shared.now))
    }
}

extension View {
    /// The banner as a list row: full width, no row background.
    func bannerRow() -> some View {
        listRowInsets(EdgeInsets()).listRowBackground(Color.clear).listRowSeparator(.hidden)
    }

    func card() -> some View {
        padding(12).background(.background.secondary, in: RoundedRectangle(cornerRadius: 14))
    }
}
