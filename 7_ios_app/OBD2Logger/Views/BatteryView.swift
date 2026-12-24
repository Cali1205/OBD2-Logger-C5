import Charts
import SwiftUI

/// Everything the car says about its batteries. Only what has a value is shown.
struct BatteryView: View {
    @Environment(LoggerLink.self) private var link

    private static let level = ["soc_pct", "soc_bms_pct", "energy_content_kwh", "battery_kwh"]
    private static let cells = ["cell_max_v", "cell_min_v", "cell_soc_max_pct", "cell_soc_min_pct"]
    private static let modules = (1...18).map { String(format: "batt_mod_t_%02d", $0) }
    private static let temperatures = ["batt_temp_min_c", "batt_temp_max_c", "batterie_c", "coolant_in_c", "coolant_out_c",
                                       "ptc_current_a", "batt_ptc_t1_c", "batt_ptc_t2_c"]
    private static let power = ["voltage_v", "current_a", "power_kw", "charge_limit_a", "discharge_limit_a"]
    private static let aux = ["aux12_v", "aux12_soc_pct", "aux12_t_c", "aux12_resistance_mohm"]
    private static let totals = ["charged_kwh", "discharge_kwh"]

    var body: some View {
        List {
            ConnectionBanner().bannerRow()
            section("Charge level", Self.level)
            if has(Self.cells) {
                Section {
                    rows(Self.cells)
                    if let mv = CarSummary.spreadMillivolts(max: link.session.signals["cell_max_v"], min: link.session.signals["cell_min_v"]) {
                        LabeledContent("Spread", value: "\(mv) mV")
                    }
                } header: {
                    Text("Cells")
                } footer: {
                    Text("Spread is the difference between the highest and the lowest cell voltage.")
                }
            }
            if has(Self.temperatures) || has(Self.modules) {
                Section("Temperatures") {
                    rows(Self.temperatures)
                    if has(Self.modules) {
                        ModuleChart(names: Self.modules)
                        DisclosureGroup("Each module") { rows(Self.modules) }
                    }
                }
            }
            section("Voltage and current", Self.power)
            section("12 V battery", Self.aux)
            section("Totals", Self.totals)
        }
        .overlay {
            if ![Self.level, Self.cells, Self.temperatures, Self.modules, Self.power, Self.aux, Self.totals].contains(where: has) {
                ContentUnavailableView("No battery values yet", systemImage: "battery.0",
                                       description: Text("They arrive while the car is on or charging."))
            }
        }
        .navigationTitle("Battery")
    }

    private func has(_ names: [String]) -> Bool { names.contains { link.session.signals[$0] != nil } }

    @ViewBuilder
    private func section(_ title: String, _ names: [String]) -> some View {
        if has(names) {
            Section(title) { rows(names) }
        }
    }

    private func rows(_ names: [String]) -> some View {
        ForEach(names.filter { link.session.signals[$0] != nil }, id: \.self) { SignalRow(name: $0) }
    }
}

/// One value with its age; leads to its history.
struct SignalRow: View {
    @Environment(LoggerLink.self) private var link
    let name: String

    var body: some View {
        let signals = link.session.signals
        let stale = signals.isStale(name, now: Clock.shared.now)
        NavigationLink {
            SignalDetail(name: name)
        } label: {
            ViewThatFits(in: .horizontal) {
                HStack {
                    Text(Signals.info(name).title)
                    Spacer()
                    value(stale: stale, alignment: .trailing)
                }
                VStack(alignment: .leading) {
                    Text(Signals.info(name).title)
                    value(stale: stale, alignment: .leading)
                }
            }
        }
    }

    private func value(stale: Bool, alignment: HorizontalAlignment) -> some View {
        VStack(alignment: alignment) {
            Text(Format.signal(name, link.session.signals[name])).monospacedDigit()
                .foregroundStyle(stale ? Color.secondary : Color.primary)
            AgeText(link.session.signals.date(of: name)).font(.caption2).foregroundStyle(.secondary)
        }
    }
}

private struct ModuleChart: View {
    @Environment(LoggerLink.self) private var link
    let names: [String]

    var body: some View {
        let values = names.enumerated().compactMap { i, name in
            link.session.signals[name].map { (module: i + 1, celsius: $0) }
        }
        VStack(alignment: .leading) {
            Text("Module temperatures (°C)").font(.subheadline).foregroundStyle(.secondary)
            Chart(values, id: \.module) { m in
                BarMark(x: .value("Module", m.module), y: .value("Temperature", m.celsius), width: .fixed(10))
                    .accessibilityLabel("Module \(m.module)")
                    .accessibilityValue("\(Format.value(m.celsius, decimals: 1)) degrees")
            }
            .chartXScale(domain: 0...19)
            .frame(height: 160)
        }
    }
}
