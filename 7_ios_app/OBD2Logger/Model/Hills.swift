/* What the hills of a trip took from the battery. */

struct Hills: Equatable {
    static let driveEfficiency = 0.93        // battery to wheel, from recorded trips of an ID. Buzz
    let climbM: Double
    let descentM: Double
    let energyKwh: Double                    // uphill lifts the weight, downhill gives back what the recuperation keeps
    let flatPer100km: Double?                // the trip's consumption without them

    init?(_ trip: Reading, massKg: Double) {
        guard let up = trip["climb_m"], let down = trip["descent_m"], massKg > 0 else { return nil }
        climbM = up; descentM = down
        let recuperation = (trip["recup_eff_pct"] ?? Self.driveEfficiency * 100) / 100
        energyKwh = massKg * 9.81 * (up / Self.driveEfficiency - down * recuperation) / 3.6e6
        if let used = trip["energy_kwh"], let km = trip["distance_km"], km >= 1 { flatPer100km = (used - energyKwh) / km * 100 }
        else { flatPer100km = nil }
    }
}
