import SwiftUI
import UniformTypeIdentifiers

struct DeviceView: View {
    @Environment(LoggerLink.self) private var link
    @State private var confirmReboot = false
    @State private var pickFirmware = false
    @State private var fileError: String?

    var body: some View {
        NavigationStack {
            List {
                ConnectionBanner().listRowInsets(EdgeInsets()).listRowBackground(Color.clear)
                if let s = link.status {
                    let st = Format.state(s.state)
                    Section("Zustand") {
                        Label(st.0, systemImage: st.2).foregroundStyle(st.1)
                        LabeledContent("Spannung Pin 16", value: "\(Format.value(s.vbat, decimals: 2)) V")
                        LabeledContent("WLAN", value: s.wifi.isEmpty ? "nicht verbunden" : s.wifi)
                        LabeledContent("Letzter Upload", value: s.upload_s < 0 ? "seit dem Start keiner" : "vor \(Format.duration(s.upload_s))")
                        if let j = s.jolt_s, j >= 0 { LabeledContent("Letzte Meldung an jolt", value: "vor \(Format.duration(j))") }
                        if s.card == false {
                            Label("Keine SD-Karte: nichts wird gespeichert, Einstellungen liegen im Logger", systemImage: "sdcard").foregroundStyle(.orange)
                        } else {
                            LabeledContent("Dateien auf der Karte", value: s.pending ? "warten auf Upload" : "alle hochgeladen")
                        }
                        LabeledContent("Abfragerunden", value: "\(s.rounds)")
                        LabeledContent("Wach seit", value: Format.duration(s.uptime_s))
                        if s.pairing { Label("Kopplung für neue iPhones offen", systemImage: "lock.open").foregroundStyle(.orange) }
                    }
                    Section {
                        Button { link.uploadNow() } label: { Label("Jetzt hochladen", systemImage: "icloud.and.arrow.up") }
                        Button { link.refreshStatus() } label: { Label("Zustand aktualisieren", systemImage: "arrow.clockwise") }
                        Button(role: .destructive) { confirmReboot = true } label: { Label("Neu starten", systemImage: "restart") }
                    } footer: {
                        Text("Hochladen braucht ein bekanntes WLAN in Reichweite, zum Beispiel den Hotspot dieses iPhones.")
                    }
                    .disabled(link.phase != .ready)
                }
                Section("Firmware") {
                    LabeledContent("Version", value: link.firmware ?? "–")
                    if let p = link.otaProgress, p < 1 {
                        ProgressView(value: p) { Text(link.otaMessage ?? "") }
                        Button("Update abbrechen", role: .destructive) { link.cancelUpdate() }
                    } else {
                        Button { pickFirmware = true } label: { Label("Update einspielen …", systemImage: "arrow.down.doc") }
                            .disabled(link.phase != .ready)
                        if let m = link.otaMessage { Text(m).font(.footnote).foregroundStyle(.secondary) }
                        if link.otaProgress == 1 { Button("Neu starten mit der neuen Version") { link.reboot() } }
                    }
                    if let fileError { Text(fileError).font(.footnote).foregroundStyle(.red) }
                }
                Section("Verbindung") {
                    LabeledContent("Logger", value: link.deviceName ?? "–")
                    if link.phase == .ready { Button("Trennen") { link.disconnect() } }
                    else if let id = link.knownDevice { Button("Verbinden") { link.connect(id) } }
                    Button("Anderen Logger wählen", role: .destructive) { link.forget() }
                }
                Section {
                    DisclosureGroup("Meldungen") {
                        ForEach(Array(link.log.suffix(60).reversed().enumerated()), id: \.offset) { _, l in
                            Text(l).font(.caption.monospaced()).textSelection(.enabled)
                        }
                    }
                }
            }
            .navigationTitle("Logger")
            .refreshable { link.refreshStatus() }
            .confirmationDialog("Logger neu starten?", isPresented: $confirmReboot, titleVisibility: .visible) {
                Button("Neu starten", role: .destructive) { link.reboot() }
            } message: {
                Text("Eine laufende Aufzeichnung wird dabei geschlossen und danach fortgesetzt.")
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
            guard data.count > 1024, data.first == 0xE9 else { fileError = "Das ist keine Firmware-Datei (obd2logger.bin aus build-logger)."; return }
            link.startUpdate(image: data)
        } catch {
            fileError = error.localizedDescription
        }
    }
}
