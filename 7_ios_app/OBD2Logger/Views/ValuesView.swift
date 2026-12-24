import Charts
import SwiftUI

/// Every value received in the last 30 minutes with its age, grouped by control unit, searchable.
/// Rows stay put: a value the logger reads only every few rounds keeps its last reading.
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
                                    VStack(alignment: .trailing) {
                                        Text(Format.signal(row.name, row.value)).monospacedDigit()
                                        Text(row.at, style: .relative).font(.caption2).monospacedDigit().foregroundStyle(.secondary)
                                    }
                                }
                            }
                        }
                    }
                }
                if !missing.isEmpty {
                    Section {
                        ForEach(missing, id: \.key) { m in
                            LabeledContent {
                                Text(m.value.text)
                            } label: {
                                Text(Signals.info(m.key).title)
                                Text(m.key).font(.caption2).foregroundStyle(.secondary)
                            }
                        }
                    } header: {
                        Text("Not answered")
                    } footer: {
                        Text("none: no answer in time · refused: the control unit does not know this value · dropped: left out after three misses until the logger restarts")
                    }
                }
            }
            .searchable(text: $query, prompt: "Search values")
            .navigationTitle("All values")
            .overlay {
                if link.session.signals.isEmpty { ContentUnavailableView("No values yet", systemImage: "car", description: Text("They arrive about every 5 seconds while the car is on.")) }
            }
        }
    }

    private var missing: [(key: String, value: MissReason)] {
        link.session.missing.filter { query.isEmpty || $0.key.localizedCaseInsensitiveContains(query) || Signals.info($0.key).title.localizedCaseInsensitiveContains(query) }
            .sorted { $0.key < $1.key }
    }

    private var groups: [(String, [(name: String, value: Double, at: Date)])] {
        let signals = link.session.signals
        let fields: [(name: String, value: Double, at: Date)] = signals.names.compactMap { name in
            signals[name].flatMap { v in signals.date(of: name).map { (name: name, value: v, at: $0) } }
        }.filter { f in
            query.isEmpty || f.name.localizedCaseInsensitiveContains(query) || Signals.info(f.name).title.localizedCaseInsensitiveContains(query)
        }
        let byGroup = Dictionary(grouping: fields) { Signals.info($0.name).group }
        return byGroup.keys.sorted().map { g in
            (g, byGroup[g]!.sorted { (Signals.info($0.name).title, $0.name) < (Signals.info($1.name).title, $1.name) })
        }
    }

    private func groupTitle(_ g: String) -> String {
        switch g {
        case "BMS": return "Battery (BMS)"
        case "VEHICLE": return "Vehicle"
        case "CLIMATE": return "Climate"
        case "CHARGER": return "Charger"
        case "AKKU11": return "12 V system"
        case "DCDC": return "DC/DC-Wandler"
        case "OCU": return "Telematics / GPS"
        case "LOGGER": return "Computed in the logger"
        case "": return "Other"
        default: return g
        }
    }
}

/// The newest value and the last 30 minutes of it.
struct SignalDetail: View {
    @Environment(LoggerLink.self) private var link
    let name: String

    var body: some View {
        let s = Signals.info(name)
        let points = link.session.signals.history(name, now: Date())
        List {
            Section {
                Text(Format.signal(name, link.session.signals[name]))
                    .font(.largeTitle.weight(.semibold)).monospacedDigit()
                if let at = link.session.signals.date(of: name) { Text(at, style: .relative).font(.caption).foregroundStyle(.secondary) }
            }
            Section("Last 30 minutes") {
                if points.count < 2 {
                    Text("Collecting values …").foregroundStyle(.secondary)
                } else {
                    Chart(points) { p in
                        LineMark(x: .value("Time", p.date), y: .value(s.unit, p.value), series: .value("Segment", p.segment))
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
                if !s.group.isEmpty { LabeledContent("ECU", value: s.group) }
            }
        }
        .navigationTitle(s.title)
        .navigationBarTitleDisplayMode(.inline)
    }
}
