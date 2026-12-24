import SwiftUI

/// CONFIG.TXT on the card, edited over Bluetooth, grouped by task. Fields, types and ranges come from the logger.
struct ConfigView: View {
    @Environment(LoggerLink.self) private var link
    @Environment(\.dismiss) private var dismiss
    @State private var draft = ConfigDraft()
    @State private var showResult = false
    @State private var confirmDiscard = false
    @State private var confirmLeave = false
    @State private var confirmBluetoothOff = false

    private var changes: [String: String] { draft.changes(link.session.config) }
    private var canSend: Bool { link.phase == .ready && !link.session.ota.busy }

    var body: some View {
        Form {
            ConnectionBanner().bannerRow()
            if link.session.config.isEmpty {
                empty
            } else {
                if link.session.configUnsaved { unsavedOnLogger }
                if !changes.isEmpty { pending }
                ForEach(ConfigCatalog.mainSections, id: \.self) { name in
                    if name == "WiFi" { WifiSection(draft: $draft) }
                    else { ConfigSection(name: name, draft: $draft) }
                }
                Section {
                    NavigationLink("Advanced") { AdvancedConfigView(draft: $draft) }
                } footer: {
                    Text("Settings are saved on the card in CONFIG.TXT (without a card in the logger). Comments are kept, the old version is kept next to it as CONFIG.BAK. They take effect after the logger restarts.")
                }
            }
        }
        .navigationTitle("Settings")
        .navigationBarBackButtonHidden(!changes.isEmpty)
        .keyboardDone()
        .toolbar {
            ToolbarItem(placement: .cancellationAction) {
                if !changes.isEmpty { Button("Back") { confirmLeave = true } }
            }
            ToolbarItem(placement: .confirmationAction) {
                Button("Save") { save() }
                    .disabled(changes.isEmpty || !draft.problems(link.session.config).isEmpty || !canSend)
            }
        }
        .task(id: link.phase) {
            // every (re)connect, so a restart after saving shows what the logger now runs with
            if link.phase == .ready && draft.isEmpty && !link.session.configLoading { link.loadConfig() }
        }
        .sheet(isPresented: $showResult, onDismiss: saveClosed) { SaveResult() }
        .confirmationDialog("Leave without saving?", isPresented: $confirmLeave, titleVisibility: .visible) {
            Button("Discard changes", role: .destructive) { draft = ConfigDraft(); dismiss() }
        }
        .confirmationDialog("Discard the changes?", isPresented: $confirmDiscard, titleVisibility: .visible) {
            Button("Discard changes", role: .destructive) { draft = ConfigDraft() }
        }
        .confirmationDialog("Turn Bluetooth off?", isPresented: $confirmBluetoothOff, titleVisibility: .visible) {
            Button("Save with Bluetooth off", role: .destructive) { send() }
        } message: {
            Text("After the restart this app can no longer reach the logger. To turn Bluetooth on again, set ble=1 in CONFIG.TXT on the card. Without a card the logger has to be flashed over USB.")
        }
    }

    @ViewBuilder private var empty: some View {
        Section {
            if link.session.configLoading { HStack { ProgressView(); Text("Loading settings …") } }
            else if link.phase == .ready { Button("Load settings") { link.loadConfig() } }
            else { Text("Connect to the logger to see its settings. It can be reached while the car is on.") }
        }
    }

    private var unsavedOnLogger: some View {
        Section {
            Label("The logger has settings it has not saved. They are lost at its next restart.", systemImage: "exclamationmark.triangle.fill")
            Button("Save them now") { save() }.disabled(!canSend)
        }
    }

    private var pending: some View {
        Section("Not saved yet") {
            ForEach(problems, id: \.self) { Label($0, systemImage: "exclamationmark.triangle.fill").foregroundStyle(.red) }
            if link.phase != .ready { Text("Not connected. Save once the logger is back.") }
            if link.session.ota.busy { Text("A firmware update is running. Save afterwards.") }
            Button("Discard changes", role: .destructive) { confirmDiscard = true }
        }
    }

    private var problems: [String] {
        let c = changes
        return link.session.config.compactMap { e in
            c[e.meta.key].flatMap { e.meta.problem(with: $0) }.map { "\(ConfigCatalog.label(e.meta.key).title): \($0)" }
        }
    }

    private func save() {
        if changes["ble"] == "0" { confirmBluetoothOff = true } else { send() }
    }

    private func send() {
        link.apply(changes: changes)
        showResult = true
    }

    /// A save that failed keeps what was typed, a refused value stays to be corrected.
    private func saveClosed() {
        let replies = link.session.replies
        guard replies.contains(where: { $0.key == nil && $0.ok }) else { return }
        for r in replies where r.ok { if let key = r.key { draft.forget(key) } }
        link.loadConfig()
    }
}
