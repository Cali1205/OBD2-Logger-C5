import Charts
import SwiftUI

/// Every value of the last round, grouped by control unit, searchable.
struct ValuesView: View {
    @Environment(LoggerLink.self) private var link
    @State private var query = ""

    var body: some View {
        NavigationStack {
            List {
                ConnectionBanner().listRowInsets(EdgeInsets()).listRowBackground(Color.clear)
                ForEach(groups, id: \.0) { entry in
                    Section(groupTitle(entry.0)) {
                        ForEach(entry.1, id: \.name) { row in
                            NavigationLink {
                                SignalDetail(name: row.name)
                            } label: {
                                HStack {
                                    VStack(alignment: .leading) {
                                        Text(Signals.info(row.name).title)
                                        Text(row.name).font(.caption2).foregroundStyle(.secondary)
                                    }
                                    Spacer()
                                    Text(Format.signal(row.name, row.value)).monospacedDigit()
                                }
                            }
                        }
                    }
                }
            }
            .searchable(text: $query, prompt: "Wert suchen")
            .navigationTitle("Alle Werte")
            .overlay {
                if link.latest == nil { ContentUnavailableView("Noch keine Werte", systemImage: "car", description: Text("Sie kommen etwa alle 5 Sekunden, solange das Auto an ist.")) }
            }
        }
    }

    private var groups: [(String, [(name: String, value: Double)])] {
        let fields = (link.latest?.fields ?? []).filter { f in
            query.isEmpty || f.name.localizedCaseInsensitiveContains(query) || Signals.info(f.name).title.localizedCaseInsensitiveContains(query)
        }
        let byGroup = Dictionary(grouping: fields) { Signals.info($0.name).group }
        return byGroup.keys.sorted().map { g in
            (g, byGroup[g]!.sorted { Signals.info($0.name).title < Signals.info($1.name).title })
        }
    }

    private func groupTitle(_ g: String) -> String {
        switch g {
        case "BMS": return "Batterie (BMS)"
        case "VEHICLE": return "Fahrzeug"
        case "CLIMATE": return "Klima"
        case "CHARGER": return "Ladegerät"
        case "AKKU11": return "Bordnetz"
        case "DCDC": return "DC/DC-Wandler"
        case "OCU": return "Telematik / GPS"
        case "LOGGER": return "Berechnet im Logger"
        case "": return "Sonstige"
        default: return g
        }
    }
}

/// The last 30 minutes of one value.
struct SignalDetail: View {
    @Environment(LoggerLink.self) private var link
    let name: String

    var body: some View {
        let s = Signals.info(name)
        let points = link.history[name] ?? []
        List {
            Section {
                Text(Format.signal(name, link.latest?[name]))
                    .font(.largeTitle.weight(.semibold)).monospacedDigit()
            }
            Section("Letzte 30 Minuten") {
                if points.count < 2 {
                    Text("Sammle Werte …").foregroundStyle(.secondary)
                } else {
                    Chart(points) { p in
                        LineMark(x: .value("Zeit", p.date), y: .value(s.unit, p.value))
                            .interpolationMethod(.monotone)
                    }
                    .chartYScale(domain: .automatic(includesZero: false))
                    .frame(height: 220)
                    if let lo = points.map(\.value).min(), let hi = points.map(\.value).max() {
                        LabeledContent("Minimum", value: Format.signal(name, lo))
                        LabeledContent("Maximum", value: Format.signal(name, hi))
                    }
                }
            }
            Section {
                LabeledContent("Name", value: name)
                if !s.group.isEmpty { LabeledContent("Steuergerät", value: s.group) }
            }
        }
        .navigationTitle(s.title)
        .navigationBarTitleDisplayMode(.inline)
    }
}
