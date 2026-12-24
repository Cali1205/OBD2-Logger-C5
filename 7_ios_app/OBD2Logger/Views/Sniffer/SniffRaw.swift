import SwiftUI

/// The frames as they came in.
struct SniffRaw: View {
    @Environment(LoggerLink.self) private var link
    @AppStorage("sniff.follow") private var follow = true

    private var sniffer: Sniffer { link.sniffer }

    var body: some View { rawFrames }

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
        .minimumScaleFactor(0.5)
        .accessibilityElement(children: .combine)
    }
}
