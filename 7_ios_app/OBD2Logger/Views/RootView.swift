import SwiftUI

struct RootView: View {
    @Environment(LoggerLink.self) private var link

    var body: some View {
        if link.knownDevice == nil && link.phase != .ready {
            ConnectView()
        } else {
            TabView {
                DashboardView().tabItem { Label("Auto", systemImage: "car.fill") }
                ValuesView().tabItem { Label("Werte", systemImage: "list.bullet.rectangle") }
                TripsView().tabItem { Label("Fahrten", systemImage: "road.lanes") }
                ConfigView().tabItem { Label("Einstellungen", systemImage: "slider.horizontal.3") }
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
            if let at = link.latestAt, Date().timeIntervalSince(at) > 30, ["active", "usb"].contains(link.status?.state ?? "") {
                return ("Seit \(Int(Date().timeIntervalSince(at))) s keine Werte", .orange)
            }
            return nil
        case .connecting: return ("Warte auf den Logger. Er ist erreichbar, solange das Auto an ist.", .secondary)
        case .pairing: return ("Verbinde …", .secondary)
        case .bluetoothOff: return ("Bluetooth ist aus", .red)
        case .unauthorized: return ("Bluetooth für die App in den Einstellungen erlauben", .red)
        case .failed(let why): return (why, .red)
        case .idle, .scanning: return ("Nicht verbunden", .secondary)
        }
    }
}
