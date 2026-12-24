import Charts
import SwiftUI

/// Every value the app knows, with its age, grouped by control unit, searchable.
/// Rows stay put: a value the logger reads only every few rounds keeps its last reading.
struct ValuesView: View {
    @Environment(LoggerLink.self) private var link
    @State private var query = ""

    var body: some View {
        let groups = self.groups
        let missing = self.missing
        NavigationStack {
            List {
                ConnectionBanner().bannerRow()
                ForEach(groups, id: \.0) { entry in
                    Section(groupTitle(entry.0)) {
                        ForEach(entry.1, id: \.self) { SignalRow(name: $0) }
                    }
                }
                if !missing.isEmpty {
                    Section("Not answered") {
                        ForEach(missing, id: \.key) { m in
                            NavigationLink {
                                SignalDetail(name: m.key)
                            } label: {
                                VStack(alignment: .leading) {
                                    Text(Signals.info(m.key).title)
                                    Text(CarSummary.missText(m.value)).font(.caption).foregroundStyle(.secondary)
                                }
                            }
                        }
                    }
                }
            }
            .searchable(text: $query, prompt: "Search values")
            .navigationTitle("All values")
            .overlay {
                if groups.isEmpty && missing.isEmpty {
                    if query.isEmpty {
                        ContentUnavailableView("No values yet", systemImage: "car", description: Text("They arrive about every 5 seconds while the car is on."))
                    } else {
                        ContentUnavailableView.search(text: query)
                    }
                }
            }
        }
    }

    private func matches(_ name: String) -> Bool {
        query.isEmpty || name.localizedCaseInsensitiveContains(query) || Signals.info(name).title.localizedCaseInsensitiveContains(query)
    }

    private var missing: [(key: String, value: MissReason)] {
        link.session.missing.filter { matches($0.key) }.sorted { $0.key < $1.key }
    }

    private var groups: [(String, [String])] {
        let byGroup = Dictionary(grouping: link.session.signals.names.filter(matches)) { Signals.info($0).group }
        return byGroup.keys.sorted().map { g in
            (g, byGroup[g]!.sorted { Signals.info($0).title.localizedStandardCompare(Signals.info($1).title) == .orderedAscending })   // module 2 before 10
        }
    }

    private func groupTitle(_ g: String) -> String {
        switch g {
        case "BMS": return "Battery (BMS)"
        case "VEHICLE": return "Vehicle"
        case "CLIMATE": return "Climate"
        case "CHARGER": return "Charger"
        case "AKKU11": return "12 V system"
        case "DCDC": return "DC/DC converter"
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
        let now = Clock.shared.now
        let points = link.session.signals.history(name, now: now)
        List {
            Section {
                Text(Format.signal(name, link.session.signals[name]))
                    .font(.largeTitle.weight(.semibold)).monospacedDigit()
                    .foregroundStyle(link.session.signals.isStale(name, now: now) ? Color.secondary : Color.primary)
                if let at = link.session.signals.date(of: name) { AgeText(at).font(.caption).foregroundStyle(.secondary) }
                if let why = link.session.missing[name] { Text(CarSummary.missText(why)).font(.caption).foregroundStyle(.secondary) }
            }
            Section("Last 30 minutes") {
                if points.count < 2 {
                    Text("Not enough values for a chart yet.").foregroundStyle(.secondary)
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
                if !s.group.isEmpty { LabeledContent("Control unit", value: s.group) }
            }
        }
        .navigationTitle(s.title)
        .navigationBarTitleDisplayMode(.inline)
    }
}
