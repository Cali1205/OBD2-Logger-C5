import SwiftUI
import UniformTypeIdentifiers

struct DeviceView: View {
    @Environment(LoggerLink.self) private var link
    @State private var confirmReboot = false
    @State private var confirmSniffer = false
    @State private var pickFirmware = false
    @State private var fileError: String?

    var body: some View {
        NavigationStack {
            List {
                ConnectionBanner().listRowInsets(EdgeInsets()).listRowBackground(Color.clear)
                if let s = link.status {
                    let st = Format.state(s.state)
                    Section("State") {
                        Label(st.0, systemImage: st.2).foregroundStyle(st.1)
                        LabeledContent("Voltage pin 16", value: "\(Format.value(s.vbat, decimals: 2)) V")
                        LabeledContent("WiFi", value: s.wifi.isEmpty ? "not connected" : s.wifi)
                        LabeledContent("Last upload", value: s.upload_s < 0 ? "none since start" : "\(Format.duration(s.upload_s)) ago")
                        if let j = s.jolt_s, j >= 0 { LabeledContent("Last report to jolt", value: "\(Format.duration(j)) ago") }
                        if s.card == false {
                            Label("No SD card: nothing is stored, settings are kept in the logger", systemImage: "sdcard").foregroundStyle(.orange)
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
                Section("Firmware") {
                    LabeledContent("Version", value: link.firmware ?? "–")
                    if let p = link.otaProgress, p < 1 {
                        ProgressView(value: p) { Text(link.otaMessage ?? "") }
                        Button("Cancel update", role: .destructive) { link.cancelUpdate() }
                    } else {
                        Button { pickFirmware = true } label: { Label("Install update …", systemImage: "arrow.down.doc") }
                            .disabled(link.phase != .ready)
                        if let m = link.otaMessage { Text(m).font(.footnote).foregroundStyle(.secondary) }
                        if link.otaProgress == 1 { Button("Restart with the new version") { link.reboot() } }
                    }
                    if let fileError { Text(fileError).font(.footnote).foregroundStyle(.red) }
                }
                Section {
                    Button { confirmSniffer = true } label: { Label("Start CAN sniffer", systemImage: "waveform.path.ecg") }
                        .disabled(link.phase != .ready)
                    Link(destination: URL(string: "http://192.168.4.1")!) { Label("Open sniffer panel", systemImage: "safari") }
                } header: {
                    Text("CAN sniffer")
                } footer: {
                    Text("Listens to another tester on a Y-cable. Join the WiFi OBD2-Sniff (password obd2sniff), then open the panel. Back to the logger: \"Back to logger\" in the panel, unplugging, or 10 minutes after the car is switched off.")
                }
                Section("Connection") {
                    LabeledContent("Logger", value: link.deviceName ?? "–")
                    if link.phase == .ready { Button("Disconnect") { link.disconnect() } }
                    else if let id = link.knownDevice { Button("Connect") { link.connect(id) } }
                    Button("Choose another logger", role: .destructive) { link.forget() }
                }
                Section {
                    DisclosureGroup("Messages") {
                        ForEach(Array(link.log.suffix(60).reversed().enumerated()), id: \.offset) { _, l in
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
            .confirmationDialog("Restart as CAN sniffer?", isPresented: $confirmSniffer, titleVisibility: .visible) {
                Button("Start sniffer") { link.startSniffer() }
            } message: {
                Text("The logger stops logging and Bluetooth, and opens its own WiFi OBD2-Sniff instead. The app reconnects once it is the logger again.")
            }
            .fileImporter(isPresented: $pickFirmware, allowedContentTypes: [UTType(filenameExtension: "bin") ?? .data, .data]) { result in
                load(result)
            }
        }
    }

    private func load(_ result: Result<URL, Error>) {
        fileError = nil
        do {
            let url = try result.get()
            let scoped = url.startAccessingSecurityScopedResource()
            defer { if scoped { url.stopAccessingSecurityScopedResource() } }
            let data = try Data(contentsOf: url)
            // an ESP32 app image starts with 0xE9; anything else is not firmware
            guard data.count > 1024, data.first == 0xE9 else { fileError = "This is not a firmware file (obd2logger.bin from build-logger)."; return }
            link.startUpdate(image: data)
        } catch {
            fileError = error.localizedDescription
        }
    }
}
