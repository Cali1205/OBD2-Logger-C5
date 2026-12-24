import SwiftUI

/// The logger's answer to each changed line, then the restart that makes it count.
struct SaveResult: View {
    @Environment(LoggerLink.self) private var link
    @Environment(\.dismiss) private var dismiss

    var body: some View {
        NavigationStack {
            List {
                Section("Logger response") {
                    if link.session.replies.isEmpty { HStack { ProgressView(); Text("Waiting …") } }
                    ForEach(Array(link.session.replies.enumerated()), id: \.offset) { _, r in
                        Label(ConfigDraft.replyText(r), systemImage: r.ok ? "checkmark.circle.fill" : "xmark.octagon.fill")
                            .foregroundStyle(r.ok ? Color.green : Color.red)
                    }
                }
                if saved {
                    Section {
                        Button("Restart now") { link.reboot(); dismiss() }
                            .disabled(link.phase != .ready || link.session.ota.busy)
                        Button("Later", role: .cancel) { dismiss() }
                    } footer: {
                        Text("The new values apply after the restart. It takes a few seconds, then the app reconnects by itself.")
                    }
                } else if failed {
                    Section { Text("What you typed is kept. Connect to the logger and save again.") }
                }
            }
            .navigationTitle("Save")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) { Button("Close") { dismiss() } }
            }
        }
        .presentationDetents([.medium, .large])
    }

    private var saved: Bool { link.session.replies.contains { $0.key == nil && $0.ok } }
    private var failed: Bool { link.session.replies.contains { $0.key == nil && !$0.ok } }
}
