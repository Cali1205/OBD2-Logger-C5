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
            if sniffer.loading != nil {
                ProgressView("Opening recording …").frame(maxHeight: .infinity)
            } else {
                switch page {
                case .flow: SniffFlow(search: search, selected: $selected, showRecordings: $showRecordings)
                case .dids: SniffDids(search: search) { d in
                    nameDraft = sniffer.didName(req: d.req, did: d.did)
                    naming = d
                }
                case .raw: SniffRaw()
                }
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
                    Image(systemName: "flag.fill").frame(width: 30, height: 30)
                }
                .buttonStyle(.borderedProminent)
                .buttonBorderShape(.circle)
                .tint(.orange)
                .accessibilityLabel("Set a mark")
            } else {
                Button(action: sendNote) {
                    Image(systemName: "arrow.up").fontWeight(.bold).frame(width: 30, height: 30)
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
                Label("Filter", systemImage: "line.3.horizontal.decrease.circle")
            }
            Menu {
                if let url = sniffer.recording {
                    ShareLink(item: url) { Label("Share recording (candump)", systemImage: "doc") }
                }
                if !sniffer.decoder.rows.isEmpty {
                    ShareLink(item: Transcript(make: sniffer.transcriptExport()), preview: SharePreview("Sniffer transcript")) {
                        Label("Share transcript", systemImage: "text.alignleft")
                    }
                }
                Button { showRecordings = true } label: { Label("Recordings", systemImage: "folder") }
            } label: {
                Label("Share and recordings", systemImage: "square.and.arrow.up")
            }
        }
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
