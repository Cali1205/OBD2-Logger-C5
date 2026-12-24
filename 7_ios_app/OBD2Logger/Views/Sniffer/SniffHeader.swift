import SwiftUI

/// State, numbers and the one big button.
struct SniffHeader: View {
    @Environment(LoggerLink.self) private var link
    @Environment(\.dynamicTypeSize) private var typeSize
    @ScaledMetric private var badge = 52.0

    var body: some View {
        let s = link.sniffer
        VStack(spacing: 14) {
            HStack(spacing: 14) {
                ZStack {
                    Circle().fill(tint.opacity(0.15)).frame(width: badge, height: badge)
                    Image(systemName: icon)
                        .font(.title2.weight(.semibold))
                        .foregroundStyle(tint)
                        .symbolEffect(.pulse, options: .repeating, isActive: s.state == .listening)
                }
                .accessibilityHidden(true)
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
            LazyVGrid(columns: Array(repeating: GridItem(.flexible()), count: typeSize.isAccessibilitySize ? 2 : 4)) {
                Stat(label: "Frames", value: s.frames.formatted())
                Stat(label: "per second", value: s.state == .listening ? Int(s.rate.rounded()).formatted() : "–")
                Stat(label: "Requests", value: s.decoder.requests.formatted())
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
            .disabled(s.state == .stopping || (!s.running && (link.phase != .ready || link.session.ota.busy)))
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
            if link.session.ota.busy { return "A firmware update is running. Start listening afterwards." }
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
        .accessibilityElement(children: .combine)
    }
}
