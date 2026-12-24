import SwiftUI

/// Earlier sessions: open, share, delete. They are also in the Files app under OBD2 Logger › Sniffs.
struct RecordingsView: View {
    @Environment(LoggerLink.self) private var link
    @Environment(\.dismiss) private var dismiss
    @State private var doomed: URL?

    var body: some View {
        let s = link.sniffer
        NavigationStack {
            List {
                if s.recordings.isEmpty {
                    ContentUnavailableView("No recordings", systemImage: "folder",
                                           description: Text("Each listening session is saved here and in the Files app under OBD2 Logger › Sniffs."))
                }
                Section {
                    ForEach(s.recordings, id: \.self) { url in row(url) }
                } footer: {
                    if s.running { Text("Stop listening to open another recording.") }
                }
            }
            .navigationTitle("Recordings")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .confirmationAction) { Button("Done") { dismiss() } }
            }
            .onAppear { s.refreshRecordings() }
            .confirmationDialog("Delete this recording?", isPresented: Binding(get: { doomed != nil }, set: { if !$0 { doomed = nil } }),
                                titleVisibility: .visible, presenting: doomed) { url in
                Button("Delete", role: .destructive) { s.delete(url) }
            } message: { url in
                Text("The recording of \(Self.title(url)) is removed from this iPhone for good.")
            }
        }
    }

    private func row(_ url: URL) -> some View {
        let s = link.sniffer
        let current = url == s.recording
        return HStack(spacing: 12) {
            Button {
                s.open(url)
                dismiss()
            } label: {
                HStack(spacing: 12) {
                    Image(systemName: current ? "waveform.circle.fill" : "waveform.circle")
                        .font(.title2)
                        .foregroundStyle(current ? Color.accentColor : Color.secondary)
                    VStack(alignment: .leading, spacing: 2) {
                        Text(Self.title(url)).font(.body)
                        Text(ByteCountFormatter.string(fromByteCount: Int64(Sniffer.size(url)), countStyle: .file)
                             + (current ? (s.running ? " · recording now" : " · shown") : ""))
                            .font(.caption)
                            .foregroundStyle(.secondary)
                    }
                    Spacer()
                }
                .frame(minHeight: 44)
                .contentShape(Rectangle())
            }
            .buttonStyle(.borderless)
            .foregroundStyle(.primary)
            .disabled(s.running)
            ShareLink(item: url) {
                Image(systemName: "square.and.arrow.up").frame(minWidth: 44, minHeight: 44)
            }
            .buttonStyle(.borderless)
            .accessibilityLabel("Share recording")
        }
        .swipeActions {
            if !(s.running && current) {
                Button { doomed = url } label: { Label("Delete", systemImage: "trash") }.tint(.red)
            }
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
