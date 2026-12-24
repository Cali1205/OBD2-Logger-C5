import SwiftUI

/// The settings of one group of the catalog, nothing if the logger sent none of them.
struct ConfigSection: View {
    @Environment(LoggerLink.self) private var link
    let name: String
    @Binding var draft: ConfigDraft

    var body: some View {
        let entries = link.session.config.filter { ConfigCatalog.label($0.meta.key).section == name }
        if !entries.isEmpty {
            Section(name == "InfluxDB" ? "Upload (InfluxDB)" : name) {
                ForEach(entries) { e in ConfigRow(entry: e, draft: $draft) }
            }
        }
    }
}

struct ConfigRow: View {
    let entry: ConfigEntry
    @Binding var draft: ConfigDraft

    private var text: Binding<String> {
        Binding(get: { draft.text(entry) }, set: { draft.set(entry.meta.key, $0) })
    }

    var body: some View {
        let l = ConfigCatalog.label(entry.meta.key)
        VStack(alignment: .leading, spacing: 4) {
            if l.toggle {
                Toggle(l.title, isOn: Binding(get: { text.wrappedValue == "1" }, set: { text.wrappedValue = $0 ? "1" : "0" }))
            } else {
                LabeledContent(l.title) {
                    field(l)
                        .multilineTextAlignment(.trailing)
                        .autocorrectionDisabled()
                        .textInputAutocapitalization(.never)
                }
            }
            if let p = entry.meta.problem(with: text.wrappedValue), !(entry.meta.secret && text.wrappedValue.isEmpty) {
                Text(p).font(.caption).foregroundStyle(.red)
            } else if !l.help.isEmpty {
                Text(l.help).font(.caption).foregroundStyle(.secondary)
            }
            if entry.meta.secret && entry.value == "***" && entry.meta.canBeEmpty {
                if draft.isCleared(entry.meta.key) {
                    Text("Will be removed when you save").font(.caption)
                } else {
                    Button(role: .destructive) { draft.clear(entry.meta.key) } label: {
                        Text("Remove the stored value").font(.callout).frame(minHeight: 44)
                    }
                    .buttonStyle(.borderless)
                }
            }
        }
    }

    private var placeholder: String {
        if draft.isCleared(entry.meta.key) { return "will be removed" }
        return entry.value == "***" ? "set, unchanged" : "not set"
    }

    @ViewBuilder private func field(_ l: ConfigLabel) -> some View {
        let unit = l.unit.isEmpty ? "" : " \(l.unit)"
        if entry.meta.secret {
            SecureField(placeholder, text: text)
                .keyboardType(entry.meta.key == "ble_pin" ? .numberPad : .default)
        } else {
            switch entry.meta.type {
            case .int: TextField("number\(unit)", text: text).keyboardType(entry.meta.key == "can_pad" ? .asciiCapable : .numberPad)
            case .real: TextField("number\(unit)", text: text).keyboardType(.decimalPad)
            case .str: TextField(entry.meta.key.contains("url") ? "https://…" : "", text: text)
                .keyboardType(entry.meta.key.contains("url") ? .URL : .default)
            }
        }
    }
}

extension View {
    /// Number pads have no return key, so the keyboard needs its own way out.
    @MainActor func keyboardDone() -> some View {
        scrollDismissesKeyboard(.interactively)
            .toolbar {
                ToolbarItemGroup(placement: .keyboard) {
                    Spacer()
                    Button("Done") { UIApplication.shared.sendAction(#selector(UIResponder.resignFirstResponder), to: nil, from: nil, for: nil) }
                }
            }
    }
}
