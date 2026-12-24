import SwiftUI

struct RootView: View {
    @Environment(LoggerLink.self) private var link

    var body: some View {
        if link.knownDevice == nil && link.phase != .ready {
            ConnectView()
        } else {
            TabView {
                DashboardView().tabItem { Label("Car", systemImage: "car.fill") }
                TripsView().tabItem { Label("Trips", systemImage: "road.lanes") }
                if link.hasCar2X { Car2XView().tabItem { Label("Car2X", systemImage: "dot.radiowaves.left.and.right") } }
                ValuesView().tabItem { Label("Values", systemImage: "list.bullet.rectangle") }
                DeviceView().tabItem { Label("Logger", systemImage: "cpu") }
            }
        }
    }
}
