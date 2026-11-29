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
                            Text("Suche Logger …").foregroundStyle(.secondary)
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
                    Text("Der Logger ist erreichbar, solange das Auto an ist, und in den ersten Minuten nach dem Einstecken. Beim ersten Verbinden fragt das iPhone nach der PIN aus der CONFIG.TXT (Voreinstellung 123456). Koppeln geht nur in den ersten 5 Minuten nach dem Einstecken.")
                }
                if case .failed(let why) = link.phase {
                    Section { Text(why).foregroundStyle(.red) }
                }
            }
            .navigationTitle("Logger verbinden")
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
        .accessibilityLabel("Empfang \(bars) von 3")
    }
}
