import SwiftUI
import UniformTypeIdentifiers

/// Trips and charges the logger closed, kept in the app. The logger hands over the last eight on every connect.
struct TripsView: View {
    private enum Filter: String, CaseIterable {
        case all = "All", trips = "Trips", charging = "Charging"

        func shows(_ kind: Summary.Kind) -> Bool { self == .all || (self == .trips) == (kind == .trip) }
    }

    @Environment(LoggerLink.self) private var link
    @State private var filter = Filter.all
    @AppStorage("price_per_kwh") private var price = 0.0

    var body: some View {
        let summaries = link.session.summaries
        NavigationStack {
            List {
                Section { ConnectionBanner().bannerRow() }
                if !summaries.isEmpty {
                    Picker("Show", selection: $filter) {
                        ForEach(Filter.allCases, id: \.self) { Text($0.rawValue) }
                    }
                    .pickerStyle(.segmented)
                    totals(summaries)
                    list(summaries.filter { filter.shows($0.kind) })
                }
            }
            .navigationTitle("Trips & charging")
            .toolbar {
                if !summaries.isEmpty {
                    ShareLink(item: CsvExport(summaries: summaries), preview: SharePreview("Trips and charging (CSV)")) {
                        Label("Export CSV", systemImage: "square.and.arrow.up")
                    }
                }
            }
            .overlay {
                if summaries.isEmpty {
                    ContentUnavailableView("Nothing finished yet", systemImage: "road.lanes", description: Text(emptyText))
                }
            }
        }
    }

    private func totals(_ summaries: [Summary]) -> some View {
        let month = TripStats.months(summaries, calendar: .current)
            .first { Calendar.current.isDate($0.start, equalTo: Date(), toGranularity: .month) }
        return Section("This month") {
            TotalsRows(stats: month?.stats ?? TripStats([]), price: price,
                       trips: filter.shows(.trip), charging: filter.shows(.charge))
            NavigationLink("Months") { MonthsView() }
        }
    }

    @ViewBuilder
    private func list(_ shown: [Summary]) -> some View {
        if shown.isEmpty {
            Text(filter == .trips ? "No trips yet" : "No charging sessions yet").foregroundStyle(.secondary)
        }
        ForEach(CarSummary.sections(shown, calendar: .current), id: \.month) { section in
            Section(section.month.map { $0.formatted(.dateTime.month(.wide).year()) } ?? "Date unknown") {
                ForEach(section.items) { s in
                    NavigationLink { TripDetailView(summary: s) } label: { SummaryRow(summary: s) }
                }
            }
        }
    }

    private var emptyText: String {
        let gap = link.session.config.first { $0.meta.key == "trip_gap_s" }.flatMap { Int($0.value) }
        let standstill = gap.map { Format.duration($0) } ?? "a few minutes"
        return "A trip ends after \(standstill) of standstill, a charging session shortly after charging stops. The logger keeps the last eight and hands them over when the app connects."
    }
}

private struct SummaryRow: View {
    let summary: Summary

    var body: some View {
        let r = summary.reading
        HStack(spacing: 12) {
            Image(systemName: summary.kind == .trip ? "car.fill" : "bolt.car.fill")
                .foregroundStyle(summary.kind == .trip ? Color.blue : Color.green)
                .accessibilityHidden(true)
            VStack(alignment: .leading, spacing: 2) {
                Text(summary.kind == .trip ? "Trip" : (r["dc"] == 1 ? "Fast charging (DC)" : "Charging (AC)")).font(.headline)
                Text(summary.started?.formatted(date: .abbreviated, time: .shortened) ?? "Date unknown")
                    .font(.caption).foregroundStyle(.secondary)
                Text(details).font(.subheadline).foregroundStyle(.secondary)
            }
        }
    }

    private var details: String {
        let r = summary.reading
        var parts: [String] = []
        if let d = r["duration_s"] { parts.append(Format.duration(Int(d))) }
        if summary.kind == .trip, let km = r["distance_km"] { parts.append("\(Format.value(km, decimals: 1)) km") }
        if let e = r["energy_kwh"] { parts.append("\(Format.value(e, decimals: 1)) kWh") }
        if summary.kind == .trip, let c = r["kwh_per_100km"] { parts.append("\(Format.value(c, decimals: 1)) kWh/100 km") }
        if let a = r["soc_start"], let b = r["soc_end"] { parts.append("\(Int(a.rounded())) → \(Int(b.rounded())) %") }
        return parts.joined(separator: " · ")
    }
}

/// The CSV file is written when it is shared, not before.
private struct CsvExport: Transferable {
    let summaries: [Summary]

    static var transferRepresentation: some TransferRepresentation {
        FileRepresentation(exportedContentType: .commaSeparatedText) { export in
            let url = FileManager.default.temporaryDirectory.appendingPathComponent("trips.csv")
            try Data(TripStats.csv(export.summaries).utf8).write(to: url, options: .atomic)
            return SentTransferredFile(url)
        }
    }
}
