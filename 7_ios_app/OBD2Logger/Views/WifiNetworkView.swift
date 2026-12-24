import SwiftUI

/// One of the logger's WiFi slots: the settings wifi<n>_ssid and wifi<n>_pass.
struct WifiSlot: Identifiable {
    let id: Int
    let ssid: ConfigEntry
    let pass: ConfigEntry?

    static func all(_ config: [ConfigEntry]) -> [WifiSlot] {
        (1...4).compactMap { i in
            config.first { $0.id == "wifi\(i)_ssid" }.map { ssid in
                WifiSlot(id: i, ssid: ssid, pass: config.first { $0.id == "wifi\(i)_pass" })
            }
        }
    }
}

/// One row per network, plus a free slot to add one.
struct WifiSection: View {
    @Environment(LoggerLink.self) private var link
    @Binding var draft: ConfigDraft

    var body: some View {
        let slots = WifiSlot.all(link.session.config)
        // a row must not vanish while its page is open, or the page closes: so stored names count too
        let firstFree = slots.first { $0.ssid.value.isEmpty }?.id
        let nextFree = slots.first { $0.ssid.value.isEmpty && draft.text($0.ssid).isEmpty }?.id
        let shown = slots.filter { !$0.ssid.value.isEmpty || !draft.text($0.ssid).isEmpty || $0.id == firstFree || $0.id == nextFree }
        if !slots.isEmpty {
            Section {
                ForEach(shown) { slot in
                    NavigationLink { WifiNetworkView(slot: slot, draft: $draft) } label: { label(slot) }
                }
            } header: {
                Text("WiFi")
            } footer: {
                Text("The logger connects to the strongest of these networks.")
            }
        }
    }

    @ViewBuilder private func label(_ slot: WifiSlot) -> some View {
        let name = draft.text(slot.ssid)
        if !name.isEmpty { Label(name, systemImage: "wifi") }
        else if !slot.ssid.value.isEmpty { Label("\(slot.ssid.value): removed when you save", systemImage: "wifi.slash") }
        else { Label("Add a network", systemImage: "plus") }
    }
}

struct WifiNetworkView: View {
    @Environment(\.dismiss) private var dismiss
    let slot: WifiSlot
    @Binding var draft: ConfigDraft
    @State private var pick = false
    @State private var confirmRemove = false

    var body: some View {
        Form {
            Section {
                ConfigRow(entry: slot.ssid, draft: $draft)
                Button { pick = true } label: { Label("Search for networks", systemImage: "magnifyingglass") }
            }
            if let pass = slot.pass {
                Section { ConfigRow(entry: pass, draft: $draft) }
            }
            Section {
                Button("Remove this network", role: .destructive) { confirmRemove = true }
                    .disabled(draft.text(slot.ssid).isEmpty)
                    .confirmationDialog("Remove this network?", isPresented: $confirmRemove, titleVisibility: .visible) {
                        Button("Remove", role: .destructive) { remove() }
                    } message: {
                        Text("The name and password are removed from the logger when you save.")
                    }
            } footer: {
                Text("Go back to Settings to save changes.")
            }
        }
        .navigationTitle("WiFi network")
        .navigationBarTitleDisplayMode(.inline)
        .keyboardDone()
        .sheet(isPresented: $pick) { WifiPicker { draft.set(slot.ssid.id, $0) } }
    }

    private func remove() {
        draft.set(slot.ssid.id, "")
        if let pass = slot.pass { draft.clear(pass.id) }
        dismiss()
    }
}
