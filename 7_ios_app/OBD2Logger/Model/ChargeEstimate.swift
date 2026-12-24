/* How long until the battery reaches a state of charge, at the power it takes now. */
import Foundation

enum ChargeEstimate {
    private static let plausibleKwh = 20.0...150.0

    /// `powerKw` positive = into the battery. nil: not charging, or the data does not allow a guess.
    static func minutes(to target: Double, soc: Double?, powerKw: Double?, energyContentKwh: Double?, batteryKwh: Double?) -> Double? {
        guard let soc, let p = powerKw, (0...100).contains(soc), target <= 100, p > 0.3, p < 400 else { return nil }
        if p > 22 && target > 80 { return nil }        // DC tapers above 80 %: a straight line would be far off
        let fromContent = energyContentKwh.flatMap { soc >= 5 ? $0 / soc * 100 : nil }
        guard let capacity = [fromContent, batteryKwh].compactMap({ $0 }).first(where: { plausibleKwh.contains($0) }) else { return nil }
        return max(0, target - soc) / 100 * capacity / p * 60
    }
}
