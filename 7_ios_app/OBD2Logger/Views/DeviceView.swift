import SwiftUI
import UniformTypeIdentifiers

struct DeviceView: View {
    @Environment(LoggerLink.self) private var link
    @State private var confirmReboot = false
    @State private var pickFirmware = false
    @State private var fileError: String?
    @State private var github: GitHubFirmware.Release?
    @State private var githubError: String?
    @State private var checking = false

    var body: some View {
        NavigationStack {
            List {
                ConnectionBanner().listRowInsets(EdgeInsets()).listRowBackground(Color.clear)
                if let s = link.session.status {
                    let live = link.phase == .ready
                    let st = live ? Format.state(s.loggerState) : ("Not reachable – logger off or out of range", Color.secondary, "antenna.radiowaves.left.and.right.slash")
                    Section(live ? "State" : "Last known state, \(link.session.statusAt?.formatted(date: .omitted, time: .shortened) ?? "")") {
                        Label(st.0, systemImage: st.2).foregroundStyle(st.1)
                        LabeledContent("Voltage pin 16", value: "\(Format.value(s.vbat, decimals: 2)) V")
                        LabeledContent("WiFi", value: s.wifi.isEmpty ? "not connected" : s.wifi)
                        if s.wifi.isEmpty, let e = s.wifi_err, !e.isEmpty {
                            Label("Last try: \(e)", systemImage: "wifi.exclamationmark").font(.footnote).foregroundStyle(.orange)
                        }
                        LabeledContent("Last upload", value: s.upload_s < 0 ? "none since start" : "\(Format.duration(s.upload_s)) ago")
                        if let j = s.jolt_s, j >= 0 { LabeledContent("Last report to jolt", value: "\(Format.duration(j)) ago") }
                        if s.card == false {
                            if s.store == "flash" {
                                Label("No SD card: rounds wait in the logger's flash (about 5 hours of driving), settings are kept in the logger", systemImage: "sdcard")
                            } else {
                                Label("No SD card: only the last few minutes wait in memory for an upload, settings are kept in the logger", systemImage: "sdcard").foregroundStyle(.orange)
                            }
                            LabeledContent("Data in the logger", value: s.pending ? "waiting for WiFi" : "all uploaded")
                        } else {
                            LabeledContent("Files on the card", value: s.pending ? "waiting for upload" : "all uploaded")
                        }
                        LabeledContent("Polling rounds", value: "\(s.rounds)")
                        LabeledContent("Awake for", value: Format.duration(s.uptime_s))
                        if s.pairing { Label("Pairing open for new iPhones", systemImage: "lock.open").foregroundStyle(.orange) }
                    }
                    Section {
                        Button { link.uploadNow() } label: { Label("Upload now", systemImage: "icloud.and.arrow.up") }
                        Button { link.refreshStatus() } label: { Label("Refresh state", systemImage: "arrow.clockwise") }
                        Button(role: .destructive) { confirmReboot = true } label: { Label("Restart", systemImage: "restart") }
                    } footer: {
                        Text("Uploading needs a known WiFi in range, for example this iPhone's hotspot.")
                    }
                    .disabled(link.phase != .ready)
                }
                Section {
                    NavigationLink {
                        SnifferView()
                    } label: {
                        HStack(spacing: 12) {
                            Image(systemName: link.sniffer.state == .listening ? "dot.radiowaves.left.and.right" : "waveform.path.ecg")
                                .font(.title3)
                                .foregroundStyle(link.sniffer.running ? Color.green : Color.accentColor)
                                .frame(width: 30)
                            VStack(alignment: .leading, spacing: 2) {
                                Text("CAN sniffer").font(.body.weight(.medium))
                                Text(link.sniffer.running ? "Listening · \(link.sniffer.frames.formatted()) frames" : "Watch what OBDeleven & co. do")
                                    .font(.caption)
                                    .foregroundStyle(.secondary)
                            }
                        }
                        .padding(.vertical, 2)
                    }
                } footer: {
                    Text("Needs an OBD Y-cable. The logger only listens while the other tester works.")
                }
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
                Section("Firmware") {
                    LabeledContent("Version", value: link.session.firmware ?? "–")
                    let ota = link.session.ota
                    if ota.busy {
                        ProgressView(value: ota.progress ?? 0) { Text(text(ota) ?? "") }
                        Button("Cancel update", role: .destructive) { link.cancelUpdate() }
                    } else {
                        Button { pickFirmware = true } label: { Label("Install update …", systemImage: "arrow.down.doc") }
                            .disabled(link.phase != .ready)
                        if let g = github {
                            if g.version != link.session.firmware {
                                Button { Task { await install(g) } } label: {
                                    Label("Install \(g.version) from GitHub", systemImage: "icloud.and.arrow.down")
                                }
                                .disabled(link.phase != .ready || checking)
                            } else {
                                Label("Same as the newest on GitHub", systemImage: "checkmark.circle").foregroundStyle(.secondary)
                            }
                        }
                        Button { Task { await check() } } label: {
                            Label(checking ? "Asking GitHub …" : "Check GitHub for a newer version", systemImage: "arrow.triangle.2.circlepath")
                        }
                        .disabled(checking)
                        if let githubError { Text(githubError).font(.footnote).foregroundStyle(.red) }
                        if let m = text(ota) { Text(m).font(.footnote).foregroundStyle(.secondary) }
                        if case .installed = ota { Button("Restart with the new version") { link.reboot() } }
                    }
                    if let fileError { Text(fileError).font(.footnote).foregroundStyle(.red) }
                }
                Section("Connection") {
                    LabeledContent("Logger", value: link.session.deviceName ?? "–")
                    if link.phase == .ready { Button("Disconnect") { link.disconnect() } }
                    else if let id = link.knownDevice { Button("Connect") { link.connect(id) } }
                    Button("Choose another logger", role: .destructive) { link.forget() }
                }
                Section {
                    DisclosureGroup("Messages") {
                        ForEach(Array(link.session.log.suffix(60).reversed().enumerated()), id: \.offset) { _, l in
                            Text(l).font(.caption.monospaced()).textSelection(.enabled)
                        }
                    }
                }
            }
            .navigationTitle("Logger")
            .refreshable { link.refreshStatus() }
            .confirmationDialog("Restart the logger?", isPresented: $confirmReboot, titleVisibility: .visible) {
                Button("Restart", role: .destructive) { link.reboot() }
            } message: {
                Text("A running recording is closed and then continued.")
            }
            .task { await check() }
            .fileImporter(isPresented: $pickFirmware, allowedContentTypes: [UTType(filenameExtension: "bin") ?? .data, .data]) { result in
                load(result)
            }
        }
    }

    private func text(_ ota: OtaState) -> String? {
        switch ota {
        case .idle: nil
        case .preparing: "Logger is preparing the update …"
        case .sending(let done, let total): "Sending \(done / 1024) of \(total / 1024) KB"
        case .verifying: "Logger is checking the update …"
        case .installed(let version): "Update sent (\(version)). Restarting starts the new version."
        case .failed(let why): "Update failed: \(why)"
        case .cancelled: "Cancelled"
        }
    }

    private func check() async {
        checking = true; githubError = nil
        do { github = try await GitHubFirmware.latest() } catch { githubError = error.localizedDescription }
        checking = false
    }

    private func install(_ r: GitHubFirmware.Release) async {
        checking = true; githubError = nil
        do {
            let data = try await GitHubFirmware.download(r)
            if FirmwareImage.isValid(data) { link.startUpdate(image: data) }
            else { githubError = "GitHub sent something that is not a firmware image." }
        } catch {
            githubError = error.localizedDescription
        }
        checking = false
    }

    private func load(_ result: Result<URL, Error>) {
        fileError = nil
        do {
            let url = try result.get()
            let scoped = url.startAccessingSecurityScopedResource()
            defer { if scoped { url.stopAccessingSecurityScopedResource() } }
            let data = try Data(contentsOf: url)
            guard FirmwareImage.isValid(data) else { fileError = "This is not a firmware file (obd2logger.bin from build-logger)."; return }
            link.startUpdate(image: data)
        } catch {
            fileError = error.localizedDescription
        }
    }
}
