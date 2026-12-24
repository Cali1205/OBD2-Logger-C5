import SwiftUI

/// The logger's own numbers and messages, for finding out why something does not work.
struct DiagnosisView: View {
    @Environment(LoggerLink.self) private var link
    @State private var confirmRestart = false

    var body: some View {
        List {
            ConnectionBanner().bannerRow()
            if let s = link.session.status {
                Section {
                    LabeledContent("Voltage at pin 16", value: "\(Format.value(s.vbat, decimals: 2)) V")
                    LabeledContent("Polling rounds", value: s.rounds.formatted())
                    LabeledContent("Powered for", value: Format.duration(s.uptime_s))
                    LabeledContent("Free memory", value: ByteCountFormatter.string(fromByteCount: Int64(s.heap), countStyle: .memory))
                    if let r = s.reset, !r.isEmpty { LabeledContent("Last start after", value: r) }
                    if let j = s.jolt_s, j >= 0 { LabeledContent("Last report to jolt", value: "\(Format.duration(j)) before this state") }
                } header: {
                    HStack(spacing: 4) { Text("State received:"); AgeText(link.session.statusAt) }
                }
            } else {
                Section { Text("Nothing heard from the logger yet. Switch the car on and stay near it.") }
            }
            Section {
                Button { link.refreshStatus() } label: { Label("Refresh state", systemImage: "arrow.clockwise") }
                    .disabled(link.phase != .ready)
                Button(role: .destructive) { confirmRestart = true } label: { Label("Restart the logger", systemImage: "restart") }
                    .disabled(link.phase != .ready || link.session.ota.busy)
                    .confirmationDialog("Restart the logger?", isPresented: $confirmRestart, titleVisibility: .visible) {
                        Button("Restart", role: .destructive) { link.reboot() }
                    } message: {
                        Text("A running recording is closed and then continued. The app reconnects by itself.")
                    }
            } footer: {
                if link.phase != .ready { Text("Needs a connection to the logger.") }
                else if link.session.ota.busy { Text("A firmware update is running.") }
            }
            Section("Messages, newest first") {
                if link.session.log.isEmpty { Text("No messages yet").foregroundStyle(.secondary) }
                ForEach(Array(link.session.log.suffix(60).reversed().enumerated()), id: \.offset) { _, line in
                    Text(line).font(.caption.monospaced()).textSelection(.enabled)
                }
            }
        }
        .navigationTitle("Diagnosis")
        .navigationBarTitleDisplayMode(.inline)
        .refreshable { link.refreshStatus() }
    }
}
