import SwiftUI

/// The control units' stored fault codes. Reads only, nothing is cleared.
struct FaultCodesView: View {
    @Environment(LoggerLink.self) private var link

    var body: some View {
        let scan = link.session.faultScan
        let units = link.session.faultUnits
        List {
            ConnectionBanner().bannerRow()
            Section {
                Text("Reads the fault codes the control units have stored. Nothing is cleared. The car has to be on, and it takes up to a minute. Codes marked sporadic are normal in any car.")
                Button { link.readFaults() } label: { Label("Read fault codes", systemImage: "magnifyingglass") }
                    .disabled(blocked != nil || scan == .running)
            } footer: {
                if let blocked { Text(blocked) }
            }
            status(scan, units: units)
            ForEach(units) { unit in
                Section(unit.ecu) {
                    ForEach(Array(unit.codes.enumerated()), id: \.offset) { _, code in row(code) }
                    if let note = unit.note { Text(note).foregroundStyle(.secondary) }
                }
            }
        }
        .navigationTitle("Fault codes")
        .navigationBarTitleDisplayMode(.inline)
        .toolbar {
            ToolbarItem(placement: .topBarTrailing) {
                ShareLink(item: FaultUnit.report(units, at: date(scan))) {
                    Label("Share as text", systemImage: "square.and.arrow.up")
                }
                .disabled(units.isEmpty || scan == .running)
            }
        }
    }

    private var blocked: String? {
        if link.phase != .ready { return "Connect to the logger first. The car has to be on." }
        if link.session.ota.busy { return "A firmware update is running." }
        if link.sniffer.running { return "Stop the CAN sniffer first." }
        return nil
    }

    private func date(_ scan: FaultScan) -> Date? {
        if case .done(let d) = scan { d } else { nil }
    }

    @ViewBuilder private func status(_ scan: FaultScan, units: [FaultUnit]) -> some View {
        switch scan {
        case .idle:
            EmptyView()
        case .running:
            Section {
                HStack {
                    ProgressView()
                    Text(units.isEmpty ? "Reading …" : "Reading … done: \(units.map(\.ecu).joined(separator: ", "))")
                }
            }
        case .done(let at):
            Section {
                Text(summary(units))
                LabeledContent("Read", value: at.formatted(date: .abbreviated, time: .shortened))
            }
        case .failed(let why):
            Section {
                Label(why, systemImage: "exclamationmark.triangle.fill")
                Text("An older logger is updated under Logger › Firmware. Otherwise switch the car on and try again.")
                    .font(.footnote).foregroundStyle(.secondary)
            }
        }
    }

    private func summary(_ units: [FaultUnit]) -> String {
        if units.allSatisfy({ $0.answer == .silent }) { return "No control unit answered. Is the car on?" }
        let codes = units.reduce(0) { $0 + $1.codes.count }
        return codes == 0 ? "No stored fault codes in the units that answered." : "Stored fault codes: \(codes)"
    }

    private func row(_ code: FaultCode) -> some View {
        Label {
            VStack(alignment: .leading, spacing: 2) {
                Text(code.text).font(.body.monospaced())
                Text(code.statusText).font(.footnote).foregroundStyle(.secondary)
            }
        } icon: {
            Image(systemName: code.activeNow ? "exclamationmark.circle.fill" : "clock.arrow.circlepath")
                .foregroundStyle(code.activeNow ? Color.orange : Color.secondary)
        }
        .textSelection(.enabled)
        .accessibilityElement(children: .combine)
    }
}
