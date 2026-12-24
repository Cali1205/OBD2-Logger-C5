import SwiftUI

struct ConnectView: View {
    @Environment(LoggerLink.self) private var link

    var body: some View {
        NavigationStack {
            List {
                Section {
                    if link.found.isEmpty {
                        HStack(spacing: 12) {
                            ProgressView()
                            Text("Looking for loggers …").foregroundStyle(.secondary)
                        }
                    }
                    ForEach(link.found.sorted { $0.rssi > $1.rssi }) { f in
                        Button {
                            link.connect(f.id)
                        } label: {
                            HStack {
                                Image(systemName: "cpu").foregroundStyle(.tint)
                                Text(f.name)
                                Spacer()
                                SignalBars(rssi: f.rssi)
                            }
                        }
                    }
                } footer: {
                    Text("The logger can be reached while the car is on and during the first minutes after plugging it in. On the first connection the iPhone asks for the PIN from CONFIG.TXT (default 123456). Pairing only works during the first 5 minutes after plugging in.")
                }
                if link.phase == .connecting || link.phase == .pairing {
                    Section {
                        HStack(spacing: 12) {
                            ProgressView()
                            Text(link.phase == .pairing ? "Pairing …" : "Connecting …")
                        }
                        Button("Cancel", role: .destructive) { link.cancelConnect(); link.startScan() }
                    }
                }
                if case .failed(let why) = link.phase {
                    Section { Text(why).foregroundStyle(.red) }
                }
            }
            .navigationTitle("Connect logger")
            .onAppear { link.startScan() }
            .onDisappear { link.stopScan() }
            .refreshable { link.startScan() }
        }
    }
}

struct SignalBars: View {
    let rssi: Int
    var body: some View {
        let bars = rssi > -60 ? 3 : rssi > -75 ? 2 : 1
        HStack(alignment: .bottom, spacing: 2) {
            ForEach(1...3, id: \.self) { i in
                RoundedRectangle(cornerRadius: 1)
                    .frame(width: 4, height: CGFloat(4 + i * 4))
                    .opacity(i <= bars ? 1 : 0.25)
            }
        }
        .foregroundStyle(.secondary)
        .accessibilityLabel("Signal \(bars) of 3")
    }
}
