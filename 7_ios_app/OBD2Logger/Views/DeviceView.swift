import SwiftUI

/// The Logger tab: how the logger is doing, and the way to everything that is done to it.
struct DeviceView: View {
    @Environment(LoggerLink.self) private var link
    @State private var release: GitHubFirmware.Release?
    @State private var confirmForget = false

    var body: some View {
        NavigationStack {
            List {
                ConnectionBanner().bannerRow()
                stateSection
                pages
                records
                connection
            }
            .navigationTitle("Logger")
            .refreshable { link.refreshStatus() }
            .task { if release == nil { release = try? await GitHubFirmware.latest() } }
        }
    }

    // MARK: state

    @ViewBuilder private var stateSection: some View {
        if let s = link.session.status {
            let live = link.phase == .ready
            Section {
                if live {
                    let st = Format.state(s.loggerState)
                    Label { Text(st.0) } icon: { Image(systemName: st.2).foregroundStyle(st.1) }
                } else {
                    Label("Not reachable: the logger is off or out of range", systemImage: "antenna.radiowaves.left.and.right.slash")
                        .foregroundStyle(.secondary)
                }
                LabeledContent("WiFi", value: s.wifi.isEmpty ? "not connected" : s.wifi)
                if s.wifi.isEmpty, let e = s.wifi_err, !e.isEmpty {
                    warning("Last WiFi attempt failed: \(e)", next: "Check the network under Settings.")
                }
                LabeledContent("Last upload") {
                    if s.upload_s < 0 { Text("none since the logger started") }
                    else { AgeText(link.session.statusAt?.addingTimeInterval(-Double(s.upload_s))) }
                }
                waiting(s)
                if let lost = s.lost, lost > 0 {
                    warning("Stored lines lost since the logger started: \(lost)", next: "The storage was full. Let the logger upload more often, for example through this iPhone or its hotspot.")
                }
                if let e = s.upload_err, !e.isEmpty {
                    warning("Last upload failed: \(e)", next: e.hasPrefix("HTTP 401") || e.hasPrefix("HTTP 403")
                            ? "The server refuses the token. Enter it again under Settings › Upload, or under Phone upload below."
                            : "Check Phone upload below, or WiFi and the upload server under Settings, then tap Upload now.")
                }
                if s.pairing { Label("Pairing is open for new iPhones", systemImage: "lock.open") }
                Button { link.uploadNow() } label: { Label("Upload now", systemImage: "icloud.and.arrow.up") }
                    .disabled(!live || link.session.ota.busy)
            } header: {
                if live { Text("State") }
                else { HStack(spacing: 4) { Text("Last known state:"); AgeText(link.session.statusAt) } }
            } footer: {
                Text("While driving, uploads can go through this iPhone (see Phone upload below). Otherwise the logger uses a known WiFi, for example this iPhone's hotspot.")
            }
        } else {
            Section("State") {
                Text("Nothing heard from the logger yet. Switch the car on and stay near it.")
            }
        }
    }

    @ViewBuilder private func waiting(_ s: LoggerStatus) -> some View {
        if let pct = s.buf_pct, pct >= 0 {
            VStack(alignment: .leading) {
                LabeledContent("Waiting data", value: s.pending ? "buffer \(pct) % full" : "all uploaded")
                ProgressView(value: Double(min(pct, 100)), total: 100).accessibilityHidden(true)
            }
        } else {
            LabeledContent("Waiting data", value: s.pending ? (link.phoneUpload.enabled ? "waiting for upload" : "waiting for WiFi") : "all uploaded")
        }
        if s.card == false {
            Text(s.store == "flash" ? "No SD card: data waits in the logger itself, about 5 hours of driving."
                                    : "No SD card: only the last few minutes wait for an upload.")
                .font(.footnote).foregroundStyle(.secondary)
        }
    }

    private func warning(_ problem: String, next: String) -> some View {
        Label {
            VStack(alignment: .leading, spacing: 2) {
                Text(problem)
                Text(next).font(.footnote).foregroundStyle(.secondary)
            }
        } icon: {
            Image(systemName: "exclamationmark.triangle.fill").foregroundStyle(.orange)
        }
    }

    // MARK: pages

    private var pages: some View {
        Section {
            NavigationLink { ConfigView() } label: { Label("Settings", systemImage: "slider.horizontal.3") }
            NavigationLink { PhoneUploadView() } label: { row("Phone upload", "iphone", link.phoneUpload.enabled ? "On" : nil) }
            NavigationLink { FaultCodesView() } label: { Label("Fault codes", systemImage: "wrench.and.screwdriver") }
            NavigationLink { FirmwareView(release: $release) } label: { row("Firmware", "arrow.down.circle", updateNote) }
            NavigationLink { SnifferView() } label: { row("CAN sniffer", "waveform.path.ecg", link.sniffer.running ? "Listening" : nil) }
            NavigationLink { DiagnosisView() } label: { Label("Diagnosis", systemImage: "stethoscope") }
        }
    }

    /// A `badge` on the link itself lands behind the arrow.
    private func row(_ title: String, _ icon: String, _ note: String?) -> some View {
        LabeledContent { if let note { Text(note) } } label: { Label(title, systemImage: icon) }
    }

    private var updateNote: String? {
        if link.session.ota.busy { return "Updating" }
        guard let release else { return nil }
        switch FirmwareImage.relation(installed: link.session.firmware, offered: release.version) {
        case .newer: return "Update available"
        case .otherBuild: return "Other build"
        default: return nil
        }
    }

    private var records: some View {
        Section {
            let files = link.dataLog.files
            ShareLink(items: files) {
                Label(files.isEmpty ? "Nothing recorded yet" : "Share recorded data (\(files.count) \(files.count == 1 ? "day" : "days"))",
                      systemImage: "square.and.arrow.up")
            }
            .disabled(files.isEmpty)
        } header: {
            Text("Recorded data")
        } footer: {
            Text("Everything the logger sent while the app was connected, one file per day, kept \(DataLog.keepDays) days. Also in the Files app under OBD2 Logger › Logs.")
        }
    }

    private var connection: some View {
        Section("Connection") {
            LabeledContent("Logger", value: link.session.deviceName ?? "–")
            if link.phase == .ready { Button("Disconnect") { link.disconnect() } }
            else if let id = link.knownDevice { Button("Connect") { link.connect(id) } }
            Button("Choose another logger", role: .destructive) { confirmForget = true }
                .confirmationDialog("Choose another logger?", isPresented: $confirmForget, titleVisibility: .visible) {
                    Button("Forget this logger", role: .destructive) { link.forget() }
                } message: {
                    Text("Trips, charges, recorded data and sniffer recordings stay. The app forgets which logger it uses, its last known values and the settings it has read. A new logger can be paired during the first 5 minutes after plugging it in.")
                }
        }
    }
}
