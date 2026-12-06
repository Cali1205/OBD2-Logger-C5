import SwiftUI

/// CONFIG.TXT on the card, edited over Bluetooth. Fields, types and ranges come from the logger itself.
struct ConfigView: View {
    @Environment(LoggerLink.self) private var link
    @State private var draft: [String: String] = [:]
    @State private var showResult = false

    var body: some View {
        NavigationStack {
            Form {
                ConnectionBanner().listRowInsets(EdgeInsets()).listRowBackground(Color.clear)
                if link.config.isEmpty {
                    Section {
                        if link.configLoading { HStack { ProgressView(); Text("Loading settings …") } }
                        else { Button("Load settings") { link.loadConfig() }.disabled(link.phase != .ready) }
                    }
                }
                ForEach(ConfigCatalog.sections, id: \.self) { section in
                    let entries = link.config.filter { ConfigCatalog.label($0.meta.key).section == section }
                    if !entries.isEmpty {
                        Section(section) {
                            ForEach(entries) { e in ConfigRow(entry: e, text: binding(e)) }
                        }
                    }
                }
                if !link.config.isEmpty {
                    Section {
                        Text("Settings are saved on the card in CONFIG.TXT (without a card in the logger's flash). Comments are kept, the old version is kept next to it as CONFIG.BAK. They take effect after the logger restarts.")
                            .font(.footnote).foregroundStyle(.secondary)
                    }
                }
            }
            .navigationTitle("Settings")
            .scrollDismissesKeyboard(.interactively)
            .toolbar {
                // number pads have no return key, so the keyboard needs its own way out
                ToolbarItemGroup(placement: .keyboard) {
                    Spacer()
                    Button("Done") { UIApplication.shared.sendAction(#selector(UIResponder.resignFirstResponder), to: nil, from: nil, for: nil) }
                }
                ToolbarItem(placement: .confirmationAction) {
                    Button("Save") { save() }.disabled(changes.isEmpty || !problems.isEmpty || link.phase != .ready)
                }
                ToolbarItem(placement: .cancellationAction) {
                    if !draft.isEmpty { Button("Discard") { draft = [:] } }
                }
            }
            .task(id: link.phase) {
                // every (re)connect, so a restart after saving shows what the logger now runs with
                if link.phase == .ready && draft.isEmpty && !link.configLoading { link.loadConfig() }
            }
            .sheet(isPresented: $showResult) { SaveResult(onDone: { draft = [:]; link.loadConfig() }) }
        }
    }

    private func original(_ e: ConfigEntry) -> String { e.meta.secret && e.value == "***" ? "" : e.value }

    private func binding(_ e: ConfigEntry) -> Binding<String> {
        Binding(get: { draft[e.meta.key] ?? original(e) }, set: { draft[e.meta.key] = $0 })
    }

    private var changes: [String: String] {
        var c: [String: String] = [:]
        for e in link.config {
            guard let v = draft[e.meta.key], v != original(e) else { continue }
            if e.meta.secret && v.isEmpty { continue }          // empty secret field = leave it as it is
            c[e.meta.key] = e.meta.type == .real ? v.replacingOccurrences(of: ",", with: ".") : v
        }
        return c
    }

    private var problems: [String] {
        link.config.compactMap { e in changes[e.meta.key].flatMap { e.meta.problem(with: $0) } }
    }

    private func save() {
        link.apply(changes: changes)
        showResult = true
    }
}

struct ConfigRow: View {
    let entry: ConfigEntry
    @Binding var text: String
    @State private var pickWifi = false

    var body: some View {
        let l = ConfigCatalog.label(entry.meta.key)
        VStack(alignment: .leading, spacing: 4) {
            if l.toggle {
                Toggle(l.title, isOn: Binding(get: { text == "1" }, set: { text = $0 ? "1" : "0" }))
            } else {
                LabeledContent(l.title) {
                    HStack {
                        field(l)
                            .multilineTextAlignment(.trailing)
                            .autocorrectionDisabled()
                            .textInputAutocapitalization(.never)
                        if entry.meta.key.hasSuffix("_ssid") {
                            Button { pickWifi = true } label: { Image(systemName: "magnifyingglass") }
                                .buttonStyle(.borderless)
                                .accessibilityLabel("Search for networks")
                        }
                    }
                }
                .sheet(isPresented: $pickWifi) { WifiPicker { text = $0 } }
            }
            if let p = entry.meta.problem(with: text), !(entry.meta.secret && text.isEmpty) {
                Text(p).font(.caption).foregroundStyle(.red)
            } else if !l.help.isEmpty {
                Text(l.help).font(.caption).foregroundStyle(.secondary)
            }
        }
    }

    @ViewBuilder private func field(_ l: ConfigLabel) -> some View {
        let unit = l.unit.isEmpty ? "" : " \(l.unit)"
        if entry.meta.secret {
            SecureField(entry.value == "***" ? "set, unchanged" : "not set", text: $text)
                .keyboardType(entry.meta.key == "ble_pin" ? .numberPad : .default)
        } else {
            switch entry.meta.type {
            case .int: TextField("number\(unit)", text: $text).keyboardType(entry.meta.key == "can_pad" ? .asciiCapable : .numberPad)
            case .real: TextField("number\(unit)", text: $text).keyboardType(.decimalPad)
            case .str: TextField(entry.meta.key.contains("url") ? "https://…" : "", text: $text)
                .keyboardType(entry.meta.key.contains("url") ? .URL : .default)
            }
        }
    }
}

/// The networks the logger itself sees; picking one takes its name exactly as it is sent.
struct WifiPicker: View {
    @Environment(LoggerLink.self) private var link
    @Environment(\.dismiss) private var dismiss
    let onPick: (String) -> Void

    var body: some View {
        NavigationStack {
            List {
                Section {
                    ForEach(link.networks) { n in
                        Button { onPick(n.ssid); dismiss() } label: {
                            HStack {
                                VStack(alignment: .leading, spacing: 2) {
                                    Text(n.ssid).foregroundStyle(.primary)
                                    Text("\(n.channel > 14 ? "5 GHz" : "2.4 GHz") · \(n.security == "enterprise" ? "enterprise, not supported" : n.security)")
                                        .font(.caption).foregroundStyle(.secondary)
                                }
                                Spacer()
                                Image(systemName: "wifi", variableValue: min(max(Double(n.rssi + 90) / 50, 0), 1))
                                    .accessibilityLabel("Signal \(n.rssi) dBm")
                            }
                        }
                    }
                    if link.searchingWifi { HStack { ProgressView(); Text("The logger is searching …") } }
                    else if link.networks.isEmpty { Text(link.phase == .ready ? "No networks found" : "Not connected to the logger") }
                } footer: {
                    Text("These are the networks the logger sees, not this iPhone. An iPhone hotspot only shows while Settings › Personal Hotspot is open on that iPhone, so keep it open and search again. Turn on Maximize Compatibility there: on 5 GHz the logger loses an iPhone hotspot seconds after joining. Picking a network copies its name exactly, including a ’ that the keyboard would type as '.")
                }
            }
            .navigationTitle("Networks in sight")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) { Button("Cancel") { dismiss() } }
                ToolbarItem(placement: .primaryAction) {
                    Button("Search again") { link.searchWifi() }.disabled(link.searchingWifi || link.phase != .ready)
                }
            }
            .task { link.searchWifi() }
        }
        .presentationDetents([.medium, .large])
    }
}

/// The logger's answer to each changed line, then the restart that makes it count.
struct SaveResult: View {
    @Environment(LoggerLink.self) private var link
    @Environment(\.dismiss) private var dismiss
    let onDone: () -> Void

    var body: some View {
        NavigationStack {
            List {
                Section("Logger response") {
                    if link.replies.isEmpty { HStack { ProgressView(); Text("Waiting …") } }
                    ForEach(Array(link.replies.enumerated()), id: \.offset) { _, r in
                        Label(text(r), systemImage: r.hasPrefix("ok") ? "checkmark.circle.fill" : "xmark.octagon.fill")
                            .foregroundStyle(r.hasPrefix("ok") ? Color.green : Color.red)
                    }
                }
                if saved {
                    Section {
                        Button("Restart now") { link.reboot(); onDone(); dismiss() }
                        Button("Later", role: .cancel) { onDone(); dismiss() }
                    } footer: {
                        Text("The new values apply after the restart. It takes a few seconds, then the app reconnects by itself.")
                    }
                } else if failed {
                    Section { Button("Close") { onDone(); dismiss() } }
                }
            }
            .navigationTitle("Save")
            .navigationBarTitleDisplayMode(.inline)
        }
        .presentationDetents([.medium, .large])
    }

    private var saved: Bool { link.replies.contains { $0.hasPrefix("ok save") } }
    private var failed: Bool { link.replies.contains { $0.hasPrefix("err save") } }

    private func text(_ r: String) -> String {
        let body = r.split(separator: " ", maxSplits: 1).dropFirst().first.map(String.init) ?? r
        if body.hasPrefix("save restart") { return "Saved" }
        if body.hasPrefix("save nothing") { return "Nothing changed" }
        if body.hasPrefix("save") { return "Could not save" }
        let parts = body.split(separator: " ").map(String.init)      // "set key [reason…]"
        guard parts.count >= 2 else { return body }
        let title = ConfigCatalog.label(parts[1]).title
        return r.hasPrefix("ok") ? title : "\(title): \(parts.dropFirst(2).joined(separator: " ") == "unknown key" ? "unknown" : "value not allowed")"
    }
}
