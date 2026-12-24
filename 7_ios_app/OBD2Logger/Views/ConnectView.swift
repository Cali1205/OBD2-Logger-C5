import SwiftUI

struct ConnectView: View {
    @Environment(LoggerLink.self) private var link
    @Environment(\.openURL) private var openURL

    var body: some View {
        NavigationStack {
            List {
                Section {
                    Label("Plug the logger into the car's OBD port.", systemImage: "1.circle")
                    Label("Switch the car on.", systemImage: "2.circle")
                    Label("Tap the logger below.", systemImage: "3.circle")
                    Label("Enter the PIN (default 123456). Pairing only works during the first 5 minutes after plugging in.", systemImage: "4.circle")
                } header: {
                    Text("How to connect")
                } footer: {
                    Text("Change the default PIN afterwards under Logger › Settings › Bluetooth.")
                }
                switch link.phase {
                case .bluetoothOff: blocked("Bluetooth is off. Turn it on in Control Center or iOS Settings.")
                case .unauthorized: blocked("Allow Bluetooth for this app in iOS Settings.")
                default: loggers
                }
            }
            .navigationTitle("Connect logger")
            .onAppear { link.startScan() }
            .onDisappear { link.stopScan() }
            .refreshable { link.startScan() }
        }
    }

    private func blocked(_ why: String) -> some View {
        Section {
            Label(why, systemImage: "exclamationmark.triangle.fill")
            Button("Open iOS Settings") {
                if let url = URL(string: UIApplication.openSettingsURLString) { openURL(url) }
            }
        }
    }

    @ViewBuilder private var loggers: some View {
        let connecting = link.phase == .connecting || link.phase == .pairing
        Section("Loggers in range") {
            if link.found.isEmpty {
                if link.phase == .scanning {
                    HStack(spacing: 12) {
                        ProgressView()
                        Text("Looking for loggers …").foregroundStyle(.secondary)
                    }
                } else {
                    Button("Search again") { link.startScan() }.disabled(connecting)
                }
            }
            ForEach(link.found) { f in      // in the order they were first seen, so that rows do not jump
                Button {
                    link.connect(f.id)
                } label: {
                    HStack {
                        Image(systemName: "cpu").foregroundStyle(.tint)
                        Text(f.name).foregroundStyle(.primary)
                        Spacer()
                        SignalBars(rssi: f.rssi)
                    }
                }
                .disabled(connecting)
            }
        }
        if connecting {
            Section {
                HStack(spacing: 12) {
                    ProgressView()
                    Text(link.phase == .pairing ? "Pairing …" : "Connecting …")
                }
                Button("Cancel", role: .cancel) { link.cancelConnect(); link.startScan() }
            }
        }
        if case .failed(let why) = link.phase {
            Section {
                Label(why, systemImage: "xmark.octagon.fill").foregroundStyle(.red)
                Button("Try again") { link.startScan() }
            }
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
        .accessibilityElement()
        .accessibilityLabel("Signal \(bars) of 3")
    }
}
