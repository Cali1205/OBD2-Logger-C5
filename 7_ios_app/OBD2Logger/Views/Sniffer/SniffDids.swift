import SwiftUI

/// Every data identifier the tester read or wrote, per control unit.
struct SniffDids: View {
    @Environment(LoggerLink.self) private var link
    let search: String
    let onName: (SniffDid) -> Void

    private var sniffer: Sniffer { link.sniffer }

    var body: some View { didTable }

    private var didGroups: [(ecu: String, items: [SniffDid])] {
        let q = search.trimmingCharacters(in: .whitespaces).lowercased()
        let all = sniffer.decoder.dids.values.filter { d in
            q.isEmpty || (sniffer.ecuName(d.req, ext: d.ext) + String(format: " %04x ", d.did) + sniffer.didName(req: d.req, did: d.did)
                          + " " + UDS.hex(d.val) + " " + UDS.ascii(d.val)).lowercased().contains(q)
        }
        return Dictionary(grouping: all) { sniffer.ecuName($0.req, ext: $0.ext) }
            .map { (ecu: $0.key, items: $0.value.sorted { $0.did < $1.did }) }
            .sorted { $0.ecu < $1.ecu }
    }

    @ViewBuilder private var didTable: some View {
        let groups = didGroups
        if groups.isEmpty {
            if search.isEmpty {
                ContentUnavailableView {
                    Label("No data identifiers yet", systemImage: "tablecells")
                } description: {
                    Text("Values the tester reads (22) or writes (2E) collect here per control unit. When one changes it turns yellow: flip a switch in the car, let OBDeleven read again, and look for yellow.")
                }
            } else {
                ContentUnavailableView.search(text: search)
            }
        } else {
            List {
                ForEach(groups, id: \.ecu) { g in
                    Section(g.ecu) {
                        ForEach(g.items) { d in
                            Button { onName(d) } label: { DidRow(entry: d).contentShape(Rectangle()) }
                                .buttonStyle(.plain)
                                .accessibilityHint("Names this DID")
                                .listRowBackground(rowTint(d))
                        }
                    }
                }
            }
            .listStyle(.insetGrouped)
            .scrollContentBackground(.hidden)
        }
    }

    private func rowTint(_ d: SniffDid) -> Color {
        if let at = d.changedAt, sniffer.decoder.lastT - at < 3 { return Color.yellow.opacity(0.35) }
        return d.changes > 0 ? Color.yellow.opacity(0.12) : Color(.secondarySystemGroupedBackground)
    }
}

private struct DidRow: View {
    @Environment(LoggerLink.self) private var link
    let entry: SniffDid

    var body: some View {
        let name = link.sniffer.didName(req: entry.req, did: entry.did)
        let text = UDS.ascii(entry.val)
        HStack(alignment: .top, spacing: 10) {
            VStack(alignment: .leading, spacing: 3) {
                HStack(spacing: 6) {
                    Text(String(format: "%04X", entry.did)).font(.subheadline.weight(.semibold).monospaced())
                    Text(name.isEmpty ? "tap to name" : name)
                        .font(.subheadline)
                        .foregroundStyle(name.isEmpty ? .tertiary : .primary)
                        .lineLimit(1)
                }
                Text(entry.val.isEmpty ? "(empty)" : UDS.hex(entry.val)).font(.caption.monospaced()).lineLimit(3)
                if !text.isEmpty { Text("“\(text)”").font(.caption).foregroundStyle(.secondary) }
                if let p = entry.prev {
                    Text("before: " + UDS.hex(p)).font(.caption2.monospaced()).foregroundStyle(.secondary).strikethrough().lineLimit(2)
                }
            }
            Spacer(minLength: 4)
            VStack(alignment: .trailing, spacing: 4) {
                if entry.changes > 0 {
                    Text("changed \(entry.changes)×")
                        .font(.caption2.weight(.semibold))
                        .padding(.horizontal, 7)
                        .padding(.vertical, 2)
                        .background(Color.yellow.opacity(0.45), in: Capsule())
                }
                if entry.written { Label("written", systemImage: "pencil").font(.caption2).foregroundStyle(.orange) }
                Text("read \(entry.reads)×").font(.caption2.monospacedDigit()).foregroundStyle(.tertiary)
            }
        }
        .padding(.vertical, 2)
    }
}
