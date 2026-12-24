import SwiftUI

/// Sums per month and in total, and the electricity price the costs are reckoned with.
struct MonthsView: View {
    @Environment(LoggerLink.self) private var link
    @AppStorage("price_per_kwh") private var price = 0.0
    @FocusState private var typing: Bool

    var body: some View {
        let summaries = link.session.summaries
        List {
            Section {
                LabeledContent("Price per kWh") {
                    TextField("0", value: $price, format: .number)
                        .keyboardType(.decimalPad)
                        .multilineTextAlignment(.trailing)
                        .focused($typing)
                        .accessibilityLabel("Price per kilowatt hour")
                }
            } footer: {
                Text("In \(TotalsRows.currency), for all charging. 0 hides the cost. Energy is what reached the battery: the bill is higher by the charging losses.")
            }
            ForEach(TripStats.months(summaries, calendar: .current)) { month in
                Section(month.start.formatted(.dateTime.month(.wide).year())) {
                    TotalsRows(stats: month.stats, price: price)
                }
            }
            Section("Total") {
                TotalsRows(stats: TripStats(summaries), price: price)
            }
        }
        .navigationTitle("Months")
        .toolbar {
            ToolbarItemGroup(placement: .keyboard) {
                Spacer()
                Button("Done") { typing = false }
            }
        }
    }
}

struct TotalsRows: View {
    static var currency: String { Locale.current.currency?.identifier ?? "EUR" }

    let stats: TripStats
    let price: Double
    var trips = true
    var charging = true

    var body: some View {
        if trips {
            LabeledContent("Trips", value: "\(stats.trips)")
            if stats.trips > 0 {
                LabeledContent("Distance", value: "\(Format.value(stats.distanceKm, decimals: 0)) km")
                if let c = stats.consumption {
                    LabeledContent("Consumption", value: "\(Format.value(c, decimals: 1)) kWh/100 km")
                }
                LabeledContent("Energy used", value: "\(Format.value(stats.energyKwh, decimals: 1)) kWh")
            }
        }
        if charging {
            LabeledContent("Charging sessions", value: "\(stats.charges)")
            if stats.charges > 0 {
                LabeledContent("Charged", value: "\(Format.value(stats.chargedKwh, decimals: 1)) kWh")
                LabeledContent("AC", value: "\(Format.value(stats.acKwh, decimals: 1)) kWh")
                LabeledContent("DC", value: "\(Format.value(stats.dcKwh, decimals: 1)) kWh")
                if price > 0 {
                    LabeledContent("Cost", value: stats.cost(perKwh: price).formatted(.currency(code: Self.currency)))
                }
            }
        }
    }
}
