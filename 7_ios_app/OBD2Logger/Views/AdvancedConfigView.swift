import SwiftUI

/// Polling, timing, the CAN padding byte, and keys the app does not know.
struct AdvancedConfigView: View {
    @Binding var draft: ConfigDraft

    var body: some View {
        Form {
            Section {
                Text("The defaults suit the car. Go back to Settings to save changes.")
                    .font(.footnote).foregroundStyle(.secondary)
            }
            ForEach(ConfigCatalog.advancedSections, id: \.self) { ConfigSection(name: $0, draft: $draft) }
        }
        .navigationTitle("Advanced")
        .navigationBarTitleDisplayMode(.inline)
        .keyboardDone()
    }
}
