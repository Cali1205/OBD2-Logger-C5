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
                        if link.configLoading { HStack { ProgressView(); Text("Lade Einstellungen …") } }
                        else { Button("Einstellungen laden") { link.loadConfig() }.disabled(link.phase != .ready) }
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
                        Text("Gespeichert wird auf der Karte in CONFIG.TXT. Kommentare bleiben erhalten, die alte Fassung liegt danach als CONFIG.BAK daneben. Wirksam wird es nach einem Neustart des Loggers.")
                            .font(.footnote).foregroundStyle(.secondary)
                    }
                }
            }
            .navigationTitle("Einstellungen")
            .toolbar {
                ToolbarItem(placement: .confirmationAction) {
                    Button("Speichern") { save() }.disabled(changes.isEmpty || !problems.isEmpty || link.phase != .ready)
                }
                ToolbarItem(placement: .cancellationAction) {
                    if !draft.isEmpty { Button("Verwerfen") { draft = [:] } }
                }
            }
            .task(id: link.phase) {
                if link.phase == .ready && link.config.isEmpty && !link.configLoading { link.loadConfig() }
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

    var body: some View {
        let l = ConfigCatalog.label(entry.meta.key)
        VStack(alignment: .leading, spacing: 4) {
            if l.toggle {
                Toggle(l.title, isOn: Binding(get: { text == "1" }, set: { text = $0 ? "1" : "0" }))
            } else {
                LabeledContent(l.title) {
                    field(l)
                        .multilineTextAlignment(.trailing)
                        .autocorrectionDisabled()
                        .textInputAutocapitalization(.never)
                }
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
            SecureField(entry.value == "***" ? "gesetzt, unverändert" : "nicht gesetzt", text: $text)
                .keyboardType(entry.meta.key == "ble_pin" ? .numberPad : .default)
        } else {
            switch entry.meta.type {
            case .int: TextField("Zahl\(unit)", text: $text).keyboardType(entry.meta.key == "can_pad" ? .asciiCapable : .numberPad)
            case .real: TextField("Zahl\(unit)", text: $text).keyboardType(.decimalPad)
            case .str: TextField(entry.meta.key.contains("url") ? "https://…" : "", text: $text)
                .keyboardType(entry.meta.key.contains("url") ? .URL : .default)
            }
        }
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
                Section("Antwort des Loggers") {
                    if link.replies.isEmpty { HStack { ProgressView(); Text("Warte …") } }
                    ForEach(Array(link.replies.enumerated()), id: \.offset) { _, r in
                        Label(text(r), systemImage: r.hasPrefix("ok") ? "checkmark.circle.fill" : "xmark.octagon.fill")
                            .foregroundStyle(r.hasPrefix("ok") ? Color.green : Color.red)
                    }
                }
                if saved {
                    Section {
                        Button("Jetzt neu starten") { link.reboot(); onDone(); dismiss() }
                        Button("Später", role: .cancel) { onDone(); dismiss() }
                    } footer: {
                        Text("Die neuen Werte gelten nach dem Neustart. Er dauert ein paar Sekunden, die App verbindet sich danach von selbst.")
                    }
                } else if failed {
                    Section { Button("Schließen") { onDone(); dismiss() } }
                }
            }
            .navigationTitle("Speichern")
            .navigationBarTitleDisplayMode(.inline)
        }
        .presentationDetents([.medium, .large])
    }

    private var saved: Bool { link.replies.contains { $0.hasPrefix("ok save") } }
    private var failed: Bool { link.replies.contains { $0.hasPrefix("err save") } }

    private func text(_ r: String) -> String {
        let body = r.split(separator: " ", maxSplits: 1).dropFirst().first.map(String.init) ?? r
        if body.hasPrefix("save restart") { return "Auf der Karte gespeichert" }
        if body.hasPrefix("save nothing") { return "Nichts geändert" }
        if body.hasPrefix("save") { return "Karte nicht beschreibbar" }
        let parts = body.split(separator: " ").map(String.init)      // "set key [reason…]"
        guard parts.count >= 2 else { return body }
        let title = ConfigCatalog.label(parts[1]).title
        return r.hasPrefix("ok") ? title : "\(title): \(parts.dropFirst(2).joined(separator: " ") == "unknown key" ? "unbekannt" : "Wert nicht erlaubt")"
    }
}
