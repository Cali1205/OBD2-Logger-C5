import SwiftUI

/// One request and its answer in full, and the names to give the control unit and the DID.
struct TxDetailView: View {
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
