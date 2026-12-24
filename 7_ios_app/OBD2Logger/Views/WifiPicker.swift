import SwiftUI

/// The networks the logger itself sees; picking one takes its name exactly as it is sent.
struct WifiPicker: View {
    @Environment(LoggerLink.self) private var link
    @Environment(\.dismiss) private var dismiss
    let onPick: (String) -> Void

    var body: some View {
        NavigationStack {
            List {
                Section {
                    ForEach(link.session.networks) { n in
                        Button { onPick(n.ssid); dismiss() } label: { row(n) }
                    }
                    if link.session.searchingWifi { HStack { ProgressView(); Text("The logger is searching …") } }
                    else if link.phase != .ready { Text("Not connected to the logger. Switch the car on and stay near it.") }
                    else if link.session.networks.isEmpty { Text("No networks found. Search again.") }
                } footer: {
                    Text("These are the networks the logger sees, not this iPhone. An iPhone hotspot only shows while Settings › Personal Hotspot is open on that iPhone, so keep it open and search again. Turn on Maximize Compatibility there: on 5 GHz the logger loses an iPhone hotspot seconds after joining. Picking a network copies its name exactly, including a ’ that the keyboard would type as '.")
                }
            }
            .navigationTitle("Networks in sight")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) { Button("Cancel") { dismiss() } }
                ToolbarItem(placement: .primaryAction) {
                    Button("Search again") { link.searchWifi() }.disabled(link.session.searchingWifi || link.phase != .ready)
                }
            }
            .task { link.searchWifi() }
        }
        .presentationDetents([.medium, .large])
    }

    private func row(_ n: WifiNetwork) -> some View {
        HStack {
            VStack(alignment: .leading, spacing: 2) {
                Text(n.ssid).foregroundStyle(.primary)
                Text("\(n.channel > 14 ? "5 GHz" : "2.4 GHz") · \(n.security == "enterprise" ? "enterprise, not supported" : n.security)")
                    .font(.caption).foregroundStyle(.secondary)
            }
            Spacer()
            Image(systemName: "wifi", variableValue: min(max(Double(n.rssi + 90) / 50, 0), 1))
                .accessibilityLabel(n.rssi > -60 ? "strong signal" : n.rssi > -75 ? "medium signal" : "weak signal")
        }
    }
}
