import SwiftUI
import UniformTypeIdentifiers

/// Installed and newest firmware, and the update over Bluetooth.
struct FirmwareView: View {
    @Environment(LoggerLink.self) private var link
    @Binding var release: GitHubFirmware.Release?
    @AppStorage(GitHubFirmware.betaKey) private var beta = false
    @State private var working: String?      // what is being fetched from GitHub
    @State private var problem: String?
    @State private var pickFile = false
    @State private var offer: Offer?

    private struct Offer {
        enum Source { case github(GitHubFirmware.Release), file(Data) }
        let version: String
        let source: Source
    }

    var body: some View {
        List {
            ConnectionBanner().bannerRow()
            Section {
                LabeledContent("Installed", value: link.session.firmware ?? "unknown")
            }
            if link.session.ota != .idle {
                Section("Update") { progress }
            }
            if !link.session.ota.busy {
                github
                Section {
                    Button { pickFile = true } label: { Label("Install from a file …", systemImage: "doc") }
                        .disabled(link.phase != .ready || working != nil)
                } footer: {
                    if link.phase != .ready { Text("Connect to the logger to install. The car has to be on.") }
                }
            }
        }
        .navigationTitle("Firmware")
        .navigationBarTitleDisplayMode(.inline)
        .task(id: beta) { await check() }
        .fileImporter(isPresented: $pickFile, allowedContentTypes: [UTType(filenameExtension: "bin") ?? .data, .data]) { load($0) }
        .alert("Install update?", isPresented: Binding(get: { offer != nil }, set: { if !$0 { offer = nil } }), presenting: offer) { o in
            Button("Install") { Task { await install(o) } }
            if dataAtRisk { Button("Upload first") { link.uploadNow() } }
            Button("Cancel", role: .cancel) {}
        } message: { o in
            Text(question(o))
        }
    }

    @ViewBuilder private var progress: some View {
        let ota = link.session.ota
        switch ota {
        case .idle:
            EmptyView()
        case .preparing:
            ProgressView { Text("The logger is preparing the update …") }
        case .sending(let done, let total):
            ProgressView(value: ota.progress ?? 0) {
                Text("Sending \((done / 1024).formatted()) of \((total / 1024).formatted()) KB")
            }
        case .verifying:
            ProgressView { Text("The logger is checking the update …") }
        case .installed(let version):
            Label("\(version) is installed. It starts with the next restart.", systemImage: "checkmark.circle.fill")
            Button("Restart now") { link.reboot() }.disabled(link.phase != .ready)
        case .failed(let why):
            Label("Update failed: \(why)", systemImage: "xmark.octagon.fill").foregroundStyle(.red)
            Text("The old version stays. Keep the app open and the car on, then try again.")
        case .cancelled:
            Text("Cancelled. The old version stays.")
        }
        if ota.busy {
            Text("Keep the app open and the car on.")
            Button("Cancel update", role: .destructive) { link.cancelUpdate() }
        }
    }

    private var github: some View {
        Section {
            if let working { HStack { ProgressView(); Text(working) } }
            if let release {
                LabeledContent(release.test ? "Test version" : "Version", value: release.version)
                if let d = release.published { LabeledContent("Published", value: d.formatted(date: .abbreviated, time: .omitted)) }
                let relation = FirmwareImage.relation(installed: link.session.firmware, offered: release.version)
                if relation == .same {
                    Label("This version is installed", systemImage: "checkmark.circle")
                } else {
                    if let text = note(relation) { Text(text).font(.footnote).foregroundStyle(.secondary) }
                    Button { offer = Offer(version: release.version, source: .github(release)) } label: {
                        Label(title(relation), systemImage: "icloud.and.arrow.down")
                    }
                    .disabled(link.phase != .ready || working != nil)
                }
            }
            if let problem { Text(problem).font(.footnote).foregroundStyle(.red) }
            Button { Task { await check() } } label: { Label("Check again", systemImage: "arrow.triangle.2.circlepath") }
                .disabled(working != nil)
            Toggle("Offer test versions", isOn: $beta)
        } header: {
            Text("Newest on GitHub")
        } footer: {
            Text("Test versions come earlier and are less tried. Turn this off to go back: the last regular version is offered again.")
        }
    }

    private func title(_ r: FirmwareImage.Relation) -> String {
        switch r {
        case .newer: "Install newer version"
        case .older: "Install older version"
        default: "Install this version"
        }
    }

    private func note(_ r: FirmwareImage.Relation) -> String? {
        switch r {
        case .otherBuild: "Different build: same version number, another commit."
        case .older: "Older than the installed version."
        case .unknown: "Connect once to compare with the installed version."
        default: nil
        }
    }

    private var dataAtRisk: Bool {
        guard let s = link.session.status else { return false }
        return s.pending && s.card == false      // RAM is lost with the restart, flash if the new version stores other fields
    }

    private func question(_ o: Offer) -> String {
        var t = "Installed: \(link.session.firmware ?? "unknown")\nNew: \(o.version)\n\nTakes about 4 minutes. Keep the app open and the car on."
        if dataAtRisk { t += "\n\nData still waits in the logger and may be lost. Upload it first." }
        return t
    }

    @MainActor private func check() async {
        working = "Asking GitHub …"; problem = nil
        do { release = try await GitHubFirmware.latest() } catch { problem = error.localizedDescription }
        working = nil
    }

    @MainActor private func install(_ o: Offer) async {
        switch o.source {
        case .file(let data):
            link.startUpdate(image: data)
        case .github(let r):
            working = "Downloading from GitHub …"; problem = nil
            do {
                let data = try await GitHubFirmware.download(r)
                if FirmwareImage.isValid(data) { link.startUpdate(image: data) }
                else { problem = "GitHub sent something that is not a firmware image." }
            } catch {
                problem = error.localizedDescription
            }
            working = nil
        }
    }

    private func load(_ result: Result<URL, Error>) {
        problem = nil
        do {
            let url = try result.get()
            let scoped = url.startAccessingSecurityScopedResource()
            defer { if scoped { url.stopAccessingSecurityScopedResource() } }
            let data = try Data(contentsOf: url)
            guard FirmwareImage.isValid(data) else { problem = "This is not a firmware file (obd2logger.bin from build-logger)."; return }
            offer = Offer(version: url.lastPathComponent, source: .file(data))
        } catch {
            problem = error.localizedDescription
        }
    }
}
