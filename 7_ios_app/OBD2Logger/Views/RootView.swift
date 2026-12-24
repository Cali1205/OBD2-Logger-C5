import SwiftUI

struct RootView: View {
    @Environment(LoggerLink.self) private var link

    var body: some View {
        if link.knownDevice == nil && link.phase != .ready {
            ConnectView()
        } else {
            TabView {
                DashboardView().tabItem { Label("Car", systemImage: "car.fill") }
                if link.hasCar2X { Car2XView().tabItem { Label("Car2X", systemImage: "dot.radiowaves.left.and.right") } }
                ValuesView().tabItem { Label("Values", systemImage: "list.bullet.rectangle") }
                TripsView().tabItem { Label("Trips", systemImage: "road.lanes") }
                ConfigView().tabItem { Label("Settings", systemImage: "slider.horizontal.3") }
                DeviceView().tabItem { Label("Logger", systemImage: "cpu") }
            }
        }
    }
}

/// One line at the top of every tab: is the logger there, and if not, why.
struct ConnectionBanner: View {
    @Environment(LoggerLink.self) private var link

    var body: some View {
        if let m = message {
            HStack(spacing: 8) {
                if link.phase == .connecting || link.phase == .pairing { ProgressView().controlSize(.small) }
                Text(m.text).font(.footnote)
                Spacer(minLength: 0)
            }
            .padding(.horizontal, 12).padding(.vertical, 8)
            .background(m.color.opacity(0.15), in: RoundedRectangle(cornerRadius: 10))
            .foregroundStyle(m.color)
        }
    }

    private var message: (text: String, color: Color)? {
        switch link.phase {
        case .ready:
            let state = link.session.status?.loggerState
            if link.session.signals.latestRound != nil, let at = link.session.signals.latestAt, Date().timeIntervalSince(at) > 30, state == .active || state == .usb {
                return ("No values for \(Int(Date().timeIntervalSince(at))) s", .orange)
            }
            return nil
        case .connecting: return ("Waiting for the logger. It can be reached while the car is on.", .secondary)
        case .pairing: return ("Connecting …", .secondary)
        case .bluetoothOff: return ("Bluetooth is off", .red)
        case .unauthorized: return ("Allow Bluetooth for the app in Settings", .red)
        case .failed(let why): return (why, .red)
        case .idle, .scanning: return ("Not connected", .secondary)
        }
    }
}
