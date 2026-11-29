import SwiftUI
import UniformTypeIdentifiers

/// Listens through the logger to another tester (OBDeleven …) on a Y-cable: requests with their answers,
/// the data identifiers it read or wrote, and the raw frames. Keeps recording while the other app is in front.
struct SnifferView: View {
    @Environment(LoggerLink.self) private var link
    @State private var page: Page = .flow
    @State private var search = ""
    @AppStorage("sniff.hideTesterPresent") private var hideTesterPresent = true
    @AppStorage("sniff.writesOnly") private var writesOnly = false
    @AppStorage("sniff.follow") private var follow = true
    @State private var noteText = ""
    @State private var selected: SniffTx?
    @State private var naming: SniffDid?
    @State private var nameDraft = ""
    @State private var showRecordings = false
    @FocusState private var noteFocused: Bool

    enum Page: String, CaseIterable, Identifiable {
        case flow = "Flow", dids = "DIDs", raw = "Raw"
        var id: Self { self }
    }

    private var sniffer: Sniffer { link.sniffer }

    var body: some View {
        VStack(spacing: 0) {
            SniffHeader()
                .padding(.horizontal)
                .padding(.top, 8)
            Picker("View", selection: $page) {
                ForEach(Page.allCases) { Text($0.rawValue).tag($0) }
            }
            .pickerStyle(.segmented)
            .padding(.horizontal)
            .padding(.vertical, 12)
            switch page {
            case .flow: flow
            case .dids: didTable
            case .raw: rawFrames
            }
        }
        .background(Color(.systemGroupedBackground))
        .navigationTitle("CAN sniffer")
        .navigationBarTitleDisplayMode(.inline)
        .searchable(text: $search, placement: .navigationBarDrawer(displayMode: .automatic), prompt: "Control unit, service, DID, bytes")
        .toolbar { toolbar }
        .safeAreaInset(edge: .bottom) { if sniffer.running { noteBar } }
        .sheet(item: $selected) { TxDetailView(tx: $0) }
        .sheet(isPresented: $showRecordings) { RecordingsView() }
        .alert("Name this DID", isPresented: Binding(get: { naming != nil }, set: { if !$0 { naming = nil } })) {
            TextField("e.g. daytime running lights", text: $nameDraft)
            Button("Save") {
                if let d = naming { sniffer.setName("did:\(d.req):\(d.did)", nameDraft) }
                naming = nil
            }
            Button("Cancel", role: .cancel) { naming = nil }
        } message: {
            if let d = naming { Text("\(String(format: "%04X", d.did)) on \(sniffer.ecuName(d.req, ext: d.ext))") }
        }
    }

    // MARK: flow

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
                        if r.kind == .note { NoteRow(note: r) } else { TxRow(tx: r) }
                    }
                    .id(r.id)
                    .contentShape(Rectangle())
                    .onTapGesture { if r.kind == .tx { selected = r } }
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

    // MARK: DIDs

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
                            DidRow(entry: d)
                                .contentShape(Rectangle())
                                .onTapGesture { nameDraft = sniffer.didName(req: d.req, did: d.did); naming = d }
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

    // MARK: raw

    @ViewBuilder private var rawFrames: some View {
        if sniffer.raw.isEmpty {
            ContentUnavailableView("No frames yet", systemImage: "list.bullet.rectangle", description: Text("Every CAN frame as it came in, newest at the bottom."))
        } else {
            ScrollViewReader { proxy in
                ScrollView {
                    LazyVStack(alignment: .leading, spacing: 3) {
                        ForEach(Array(sniffer.raw.enumerated()), id: \.offset) { i, f in
                            RawLine(frame: f).id(i)
                        }
                    }
                    .padding(.horizontal)
                    .padding(.vertical, 8)
                    .textSelection(.enabled)
                }
                .onChange(of: sniffer.frames) {
                    if follow { proxy.scrollTo(sniffer.raw.count - 1, anchor: .bottom) }
                }
            }
        }
    }

    // MARK: notes and toolbar

    private var noteBar: some View {
        HStack(spacing: 10) {
            TextField("Note what you tap next …", text: $noteText)
                .padding(.horizontal, 14)
                .padding(.vertical, 10)
                .background(Color(.secondarySystemBackground), in: Capsule())
                .focused($noteFocused)
                .submitLabel(.send)
                .onSubmit(sendNote)
            if noteText.isEmpty {
                Button { sniffer.mark() } label: {
                    Image(systemName: "flag.fill").frame(width: 22, height: 22)
                }
                .buttonStyle(.borderedProminent)
                .buttonBorderShape(.circle)
                .tint(.orange)
                .accessibilityLabel("Set a mark")
            } else {
                Button(action: sendNote) {
                    Image(systemName: "arrow.up").fontWeight(.bold).frame(width: 22, height: 22)
                }
                .buttonStyle(.borderedProminent)
                .buttonBorderShape(.circle)
                .accessibilityLabel("Add note")
            }
        }
        .padding(.horizontal)
        .padding(.vertical, 8)
        .background(.bar)
    }

    private func sendNote() {
        sniffer.note(noteText)
        noteText = ""
    }

    @ToolbarContentBuilder private var toolbar: some ToolbarContent {
        ToolbarItemGroup(placement: .topBarTrailing) {
            Menu {
                Toggle("Hide TesterPresent", isOn: $hideTesterPresent)
                Toggle("Writes and controls only", isOn: $writesOnly)
                Toggle("Follow new lines", isOn: $follow)
            } label: {
                Image(systemName: "line.3.horizontal.decrease.circle")
            }
            Menu {
                if let url = sniffer.recording {
                    ShareLink(item: url) { Label("Share recording (candump)", systemImage: "doc") }
                }
                if !sniffer.decoder.rows.isEmpty {
                    ShareLink(item: Transcript(make: sniffer.transcript), preview: SharePreview("Sniffer transcript")) {
                        Label("Share transcript", systemImage: "text.alignleft")
                    }
                }
                Button { showRecordings = true } label: { Label("Recordings", systemImage: "folder") }
            } label: {
                Image(systemName: "square.and.arrow.up")
            }
        }
    }
}

/// State, numbers and the one big button.
private struct SniffHeader: View {
    @Environment(LoggerLink.self) private var link

    var body: some View {
        let s = link.sniffer
        VStack(spacing: 14) {
            HStack(spacing: 14) {
                ZStack {
                    Circle().fill(tint.opacity(0.15)).frame(width: 52, height: 52)
                    Image(systemName: icon)
                        .font(.title2.weight(.semibold))
                        .foregroundStyle(tint)
                        .symbolEffect(.pulse, options: .repeating, isActive: s.state == .listening)
                }
                VStack(alignment: .leading, spacing: 3) {
                    Text(title).font(.headline)
                    TimelineView(.periodic(from: .now, by: 1)) { ctx in
                        Text(subtitle(now: ctx.date))
                            .font(.subheadline)
                            .foregroundStyle(warning ? Color.orange : Color.secondary)
                            .fixedSize(horizontal: false, vertical: true)
                    }
                }
                Spacer(minLength: 0)
            }
            HStack(spacing: 0) {
                Stat(label: "Frames", value: s.frames.formatted())
                Divider().frame(height: 30)
                Stat(label: "per second", value: s.state == .listening ? Int(s.rate.rounded()).formatted() : "–")
                Divider().frame(height: 30)
                Stat(label: "Requests", value: s.decoder.rows.filter { $0.kind == .tx }.count.formatted())
                Divider().frame(height: 30)
                Stat(label: "Lost", value: s.lost.formatted(), warn: s.lost > 0)
            }
            Button {
                if s.running { link.stopSniffing() } else { link.startSniffing() }
            } label: {
                Label(s.running ? "Stop listening" : "Start listening", systemImage: s.running ? "stop.fill" : "play.fill")
                    .font(.body.weight(.semibold))
                    .frame(maxWidth: .infinity)
            }
            .buttonStyle(.borderedProminent)
            .controlSize(.large)
            .tint(s.running ? .red : .green)
            .disabled(s.state == .stopping || (!s.running && link.phase != .ready))
        }
        .padding(16)
        .background(Color(.secondarySystemGroupedBackground), in: RoundedRectangle(cornerRadius: 22, style: .continuous))
        .animation(.easeInOut(duration: 0.25), value: s.state)
    }

    private var warning: Bool { link.sniffer.running && link.phase != .ready }

    private var title: String {
        switch link.sniffer.state {
        case .off: return link.sniffer.endReason.map { "Stopped: \($0)" } ?? "Not listening"
        case .starting: return "Starting …"
        case .listening: return "Listening"
        case .stopping: return "Stopping …"
        }
    }

    private func subtitle(now: Date) -> String {
        let s = link.sniffer
        if warning { return "Logger out of reach. It keeps listening; frames come again once it is back." }
        switch s.state {
        case .off:
            if link.phase != .ready { return "Connect to the logger first." }
            return s.frames > 0 ? "\(s.frames.formatted()) frames in \(s.recording?.lastPathComponent ?? "the recording")." : "Listen-only on a Y-cable. Nothing is sent."
        case .starting: return "The logger finishes what it is doing, then listens."
        case .stopping: return "The logger goes back to reading the car."
        case .listening:
            let secs = Int(now.timeIntervalSince(s.started ?? now))
            return "For \(secs / 60):\(String(format: "%02d", secs % 60)). Nothing is sent. Keeps recording in the background."
        }
    }

    private var icon: String {
        switch link.sniffer.state {
        case .off: return "waveform.path.ecg"
        case .starting: return "hourglass"
        case .listening: return "dot.radiowaves.left.and.right"
        case .stopping: return "stop.circle"
        }
    }

    private var tint: Color {
        switch link.sniffer.state {
        case .off: return .secondary
        case .starting, .stopping: return .orange
        case .listening: return .green
        }
    }
}

private struct Stat: View {
    let label: String
    let value: String
    var warn = false

    var body: some View {
        VStack(spacing: 2) {
            Text(value)
                .font(.title3.weight(.semibold).monospacedDigit())
                .foregroundStyle(warn ? Color.red : Color.primary)
                .contentTransition(.numericText())
                .lineLimit(1)
                .minimumScaleFactor(0.6)
            Text(label).font(.caption2).foregroundStyle(.secondary).lineLimit(1)
        }
        .frame(maxWidth: .infinity)
    }
}

/// The control unit as a coloured tag: orange when the tester changes something there.
private struct EcuBadge: View {
    let name: String
    let write: Bool

    var body: some View {
        let c: Color = write ? .orange : .accentColor
        Text(name)
            .font(.caption2.weight(.bold).monospaced())
            .lineLimit(1)
            .minimumScaleFactor(0.6)
            .frame(width: 66)
            .padding(.vertical, 5)
            .background(c.opacity(0.15), in: RoundedRectangle(cornerRadius: 7, style: .continuous))
            .foregroundStyle(c)
    }
}

private struct TxRow: View {
    @Environment(LoggerLink.self) private var link
    let tx: SniffTx

    var body: some View {
        let s = link.sniffer
        HStack(alignment: .top, spacing: 10) {
            EcuBadge(name: s.ecuName(tx.req ?? tx.rid, ext: tx.ext), write: tx.write)
            VStack(alignment: .leading, spacing: 4) {
                HStack(alignment: .firstTextBaseline, spacing: 6) {
                    Text(title(s)).font(.subheadline.weight(.semibold)).lineLimit(1)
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

private struct RawLine: View {
    let frame: SniffFrame

    var body: some View {
        let id = UDS.hexId(frame.id, ext: frame.ext)
        HStack(spacing: 12) {
            Text(String(format: "%.4f", frame.t)).foregroundStyle(.secondary)
            Text(String(repeating: " ", count: max(0, 8 - id.count)) + id).foregroundStyle(Color.accentColor)
            Text(UDS.hex(frame.data))
        }
        .font(.caption.monospaced())
        .lineLimit(1)
    }
}

/// One request and its answer in full, and the names to give the control unit and the DID.
private struct TxDetailView: View {
    @Environment(LoggerLink.self) private var link
    @Environment(\.dismiss) private var dismiss
    let tx: SniffTx
    @State private var ecuLabel = ""
    @State private var didLabel = ""

    private var unit: UInt32? { tx.req ?? tx.rid }

    var body: some View {
        let s = link.sniffer
        NavigationStack {
            List {
                Section("Request") {
                    LabeledContent("Control unit", value: s.ecuName(unit, ext: tx.ext))
                    LabeledContent("Service", value: tx.text)
                    LabeledContent("Time", value: s.timeText(tx.t))
                    if let r = tx.req { LabeledContent("Sent to", value: UDS.hexId(r, ext: tx.ext)) }
                    if !tx.q.isEmpty { Text(UDS.hex(tx.q)).font(.callout.monospaced()).textSelection(.enabled) }
                }
                Section("Answer") {
                    if let a = tx.a {
                        if tx.isNegative, a.count > 2 {
                            LabeledContent("Rejected", value: "\(UDS.hex2(a[2])) \(UDS.nrc[a[2]] ?? "")").foregroundStyle(.red)
                        }
                        if let r = tx.rid { LabeledContent("From", value: UDS.hexId(r, ext: tx.ext)) }
                        if let ms = tx.latencyMs { LabeledContent("Took", value: "\(ms) ms") }
                        let text = UDS.ascii(tx.shownAnswer ?? a)
                        if !text.isEmpty { LabeledContent("As text", value: text) }
                        Text(UDS.hex(a)).font(.callout.monospaced()).textSelection(.enabled)
                    } else {
                        Text(tx.pending > 0 ? "Pending: the control unit asked for more time" : "No answer seen").foregroundStyle(.secondary)
                    }
                }
                Section {
                    if unit != nil { TextField("Name for this control unit", text: $ecuLabel) }
                    if tx.did != nil { TextField("Name for this DID", text: $didLabel) }
                } header: {
                    Text("Names")
                } footer: {
                    Text("Kept on this iPhone and used in every recording.")
                }
            }
            .navigationTitle(tx.text)
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .confirmationAction) {
                    Button("Done") { save(s); dismiss() }
                }
            }
            .onAppear {
                if let u = unit { ecuLabel = s.names["ecu:\(u)"] ?? "" }
                if let d = tx.did, let r = tx.req { didLabel = s.names["did:\(r):\(d)"] ?? "" }
            }
        }
        .presentationDetents([.medium, .large])
    }

    private func save(_ s: Sniffer) {
        if let u = unit { s.setName("ecu:\(u)", ecuLabel) }
        if let d = tx.did, let r = tx.req { s.setName("did:\(r):\(d)", didLabel) }
    }
}

/// Earlier sessions: open, share, delete. They are also in the Files app under OBD2 Logger › Sniffs.
private struct RecordingsView: View {
    @Environment(LoggerLink.self) private var link
    @Environment(\.dismiss) private var dismiss

    var body: some View {
        let s = link.sniffer
        NavigationStack {
            List {
                if s.recordings.isEmpty {
                    ContentUnavailableView("No recordings", systemImage: "folder",
                                           description: Text("Each listening session is saved here and in the Files app under OBD2 Logger › Sniffs."))
                }
                ForEach(s.recordings, id: \.self) { url in
                    HStack(spacing: 12) {
                        Image(systemName: url == s.recording ? "waveform.circle.fill" : "waveform.circle")
                            .font(.title2)
                            .foregroundStyle(url == s.recording ? Color.accentColor : Color.secondary)
                        VStack(alignment: .leading, spacing: 2) {
                            Text(Self.title(url)).font(.body)
                            Text(ByteCountFormatter.string(fromByteCount: Int64(Sniffer.size(url)), countStyle: .file))
                                .font(.caption)
                                .foregroundStyle(.secondary)
                        }
                        Spacer()
                        ShareLink(item: url) { Image(systemName: "square.and.arrow.up") }
                            .buttonStyle(.borderless)
                    }
                    .contentShape(Rectangle())
                    .onTapGesture {
                        guard !s.running else { return }
                        s.open(url)
                        dismiss()
                    }
                    .swipeActions {
                        if !(s.running && url == s.recording) {
                            Button(role: .destructive) { s.delete(url) } label: { Label("Delete", systemImage: "trash") }
                        }
                    }
                }
            }
            .navigationTitle("Recordings")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .confirmationAction) { Button("Done") { dismiss() } }
            }
            .onAppear { s.refreshRecordings() }
        }
    }

    private static func title(_ url: URL) -> String {
        let p = DateFormatter()
        p.dateFormat = "'sniff-'yyyy-MM-dd-HHmmss"
        p.locale = Locale(identifier: "en_US_POSIX")
        guard let d = p.date(from: url.deletingPathExtension().lastPathComponent) else { return url.lastPathComponent }
        return d.formatted(date: .abbreviated, time: .shortened)
    }
}

/// The flow as text, made only when it is shared.
private struct Transcript: Transferable {
    let make: () -> String

    static var transferRepresentation: some TransferRepresentation {
        DataRepresentation(exportedContentType: .plainText) { Data($0.make().utf8) }
            .suggestedFileName("sniffer-transcript.txt")
    }
}
