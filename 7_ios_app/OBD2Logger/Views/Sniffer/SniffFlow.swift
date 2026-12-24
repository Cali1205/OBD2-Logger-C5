import SwiftUI

/// Every request with its answer, and the notes between them.
struct SniffFlow: View {
    @Environment(LoggerLink.self) private var link
    let search: String
    @Binding var selected: SniffTx?
    @Binding var showRecordings: Bool
    @AppStorage("sniff.hideTesterPresent") private var hideTesterPresent = true
    @AppStorage("sniff.writesOnly") private var writesOnly = false
    @AppStorage("sniff.follow") private var follow = true

    private var sniffer: Sniffer { link.sniffer }

    var body: some View { flow }

    private var visibleRows: [SniffTx] {
        let q = search.trimmingCharacters(in: .whitespaces).lowercased()
        var rows = sniffer.decoder.rows.filter { r in
            if r.kind == .note { return true }
            if hideTesterPresent && r.q.first == 0x3E { return false }
            if writesOnly && !r.write { return false }
            return q.isEmpty || searchText(r).contains(q)
        }
        if rows.count > 1500 { rows.removeFirst(rows.count - 1500) }      // the file keeps everything
        return rows
    }

    private func searchText(_ r: SniffTx) -> String {
        var s = sniffer.ecuName(r.req ?? r.rid, ext: r.ext) + " " + r.text + " " + UDS.hex(r.q) + " " + UDS.hex(r.a ?? [])
        if let d = r.did { s += " " + sniffer.didName(req: r.req, did: d) }
        return s.lowercased()
    }

    @ViewBuilder private var flow: some View {
        let rows = visibleRows
        if rows.isEmpty {
            emptyState
        } else {
            ScrollViewReader { proxy in
                List(rows) { r in
                    Group {
                        if r.kind == .note {
                            NoteRow(note: r)
                        } else {
                            Button { selected = r } label: { TxRow(tx: r).contentShape(Rectangle()) }
                                .buttonStyle(.plain)
                        }
                    }
                    .id(r.id)
                    .listRowBackground(r.kind == .note ? Color.yellow.opacity(0.16) : r.write ? Color.orange.opacity(0.09) : Color(.secondarySystemGroupedBackground))
                }
                .listStyle(.plain)
                .scrollContentBackground(.hidden)
                .onChange(of: rows.last?.id) { _, last in
                    if follow, let last { withAnimation(.easeOut(duration: 0.25)) { proxy.scrollTo(last, anchor: .bottom) } }
                }
            }
        }
    }

    @ViewBuilder private var emptyState: some View {
        if !search.isEmpty || (writesOnly && !sniffer.decoder.rows.isEmpty) {
            ContentUnavailableView.search(text: search)
        } else if sniffer.running {
            ContentUnavailableView {
                Label("Listening …", systemImage: "ear")
            } description: {
                Text("Now use OBDeleven as usual. Every request and answer shows up here, also while OBDeleven is in front.")
            }
        } else {
            ContentUnavailableView {
                Label("Watch another tester", systemImage: "waveform.path.ecg")
            } description: {
                Text("Plug the logger and OBDeleven into an OBD Y-cable, tap Start listening, then switch to OBDeleven. The logger only listens: it sends nothing and cannot disturb the car.")
            } actions: {
                if !sniffer.recordings.isEmpty { Button("Open a recording") { showRecordings = true } }
            }
        }
    }
}

/// The control unit as a coloured tag: orange when the tester changes something there.
private struct EcuBadge: View {
    let name: String
    let write: Bool
    @ScaledMetric private var width = 66.0

    var body: some View {
        let c: Color = write ? .orange : .accentColor
        Text(name)
            .font(.caption2.weight(.bold).monospaced())
            .lineLimit(1)
            .minimumScaleFactor(0.6)
            .frame(width: width)
            .padding(.vertical, 5)
            .background(c.opacity(0.15), in: RoundedRectangle(cornerRadius: 7, style: .continuous))
            .foregroundStyle(c)
    }
}

private struct TxRow: View {
    @Environment(LoggerLink.self) private var link
    let tx: SniffTx
    @Environment(\.dynamicTypeSize) private var typeSize

    var body: some View {
        let s = link.sniffer
        let layout = typeSize.isAccessibilitySize ? AnyLayout(VStackLayout(alignment: .leading, spacing: 4))
                                                  : AnyLayout(HStackLayout(alignment: .top, spacing: 10))
        layout {
            EcuBadge(name: s.ecuName(tx.req ?? tx.rid, ext: tx.ext), write: tx.write)
            VStack(alignment: .leading, spacing: 4) {
                HStack(alignment: .firstTextBaseline, spacing: 6) {
                    Text(title(s)).font(.subheadline.weight(.semibold)).lineLimit(typeSize.isAccessibilitySize ? nil : 1)
                    if tx.write {
                        Image(systemName: "pencil").font(.caption2).foregroundStyle(.orange).accessibilityLabel("changes something")
                    }
                    Spacer(minLength: 4)
                    if let ms = tx.latencyMs { Text("\(ms) ms").font(.caption2.monospacedDigit()).foregroundStyle(.tertiary) }
                    Text(s.timeText(tx.t)).font(.caption2.monospacedDigit()).foregroundStyle(.secondary)
                }
                if !tx.q.isEmpty {
                    Text(UDS.hex(tx.q)).font(.caption.monospaced()).foregroundStyle(.secondary).lineLimit(1)
                }
                answer
            }
        }
        .padding(.vertical, 3)
    }

    private func title(_ s: Sniffer) -> String {
        guard let d = tx.did else { return tx.text }
        let n = s.didName(req: tx.req, did: d)
        return n.isEmpty ? tx.text : "\(tx.text) · \(n)"
    }

    @ViewBuilder private var answer: some View {
        if let a = tx.a {
            if tx.isNegative {
                let code = a.count > 2 ? a[2] : 0
                Label("\(UDS.nrc[code] ?? "rejected") (\(UDS.hex2(code)))", systemImage: "xmark.octagon.fill")
                    .font(.caption.weight(.medium))
                    .foregroundStyle(.red)
            } else {
                let shown = tx.shownAnswer ?? a
                let text = UDS.ascii(shown)
                HStack(spacing: 6) {
                    Image(systemName: "arrow.turn.down.right").font(.caption2.weight(.bold)).foregroundStyle(.green)
                    Text(shown.isEmpty ? "OK" : UDS.hex(shown)).font(.caption.monospaced()).lineLimit(1)
                    if !text.isEmpty { Text("“\(text)”").font(.caption).foregroundStyle(.secondary).lineLimit(1) }
                }
            }
        } else if tx.pending > 0 {
            Label("Busy, answer pending ×\(tx.pending)", systemImage: "hourglass").font(.caption).foregroundStyle(.orange)
        } else {
            Text("no answer yet").font(.caption).foregroundStyle(.tertiary)
        }
    }
}

private struct NoteRow: View {
    @Environment(LoggerLink.self) private var link
    let note: SniffTx

    var body: some View {
        HStack(spacing: 10) {
            Image(systemName: note.text.hasPrefix("— mark") ? "flag.fill" : "text.bubble.fill").foregroundStyle(.orange)
            Text(note.text).font(.subheadline.weight(.semibold))
            Spacer(minLength: 4)
            Text(link.sniffer.timeText(note.t)).font(.caption2.monospacedDigit()).foregroundStyle(.secondary)
        }
        .padding(.vertical, 4)
    }
}
