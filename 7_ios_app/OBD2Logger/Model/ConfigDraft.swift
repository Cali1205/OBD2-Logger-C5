/* What is being edited in the settings, against what the logger sent. */
import Foundation

struct ConfigEntry: Identifiable, Equatable {
    var meta: ConfigMeta
    var value: String
    var id: String { meta.key }
}

struct ConfigDraft: Equatable {
    private var typed: [String: String] = [:]
    private var cleared: Set<String> = []

    var isEmpty: Bool { typed.isEmpty && cleared.isEmpty }

    /// A stored secret comes as "***" and shows as an empty field.
    static func original(_ e: ConfigEntry) -> String { e.meta.secret && e.value == "***" ? "" : e.value }

    func text(_ e: ConfigEntry) -> String { cleared.contains(e.meta.key) ? "" : typed[e.meta.key] ?? Self.original(e) }
    func isCleared(_ key: String) -> Bool { cleared.contains(key) }

    mutating func set(_ e: ConfigEntry, _ value: String) {
        let key = e.meta.key
        if value.isEmpty && cleared.contains(key) { return }     // a text field hands back what it shows
        typed[key] = value == Self.original(e) ? nil : value     // typed back to what it was: nothing to keep over a reload
        cleared.remove(key)
    }

    /// Removes a stored secret, which an empty field does not. Only where the logger allows an empty value.
    mutating func clear(_ key: String) {
        cleared.insert(key)
        typed[key] = nil
    }

    /// The logger has taken this one over.
    mutating func forget(_ key: String) { typed[key] = nil; cleared.remove(key) }

    func changes(_ config: [ConfigEntry]) -> [String: String] {
        var c: [String: String] = [:]
        for e in config {
            let key = e.meta.key
            if cleared.contains(key) {
                if e.meta.canBeEmpty && !e.value.isEmpty { c[key] = "" }
                continue
            }
            guard let v = typed[key], v != Self.original(e) else { continue }
            if e.meta.secret && v.isEmpty { continue }          // empty secret field = leave it as it is
            c[key] = e.meta.type == .real ? v.replacingOccurrences(of: ",", with: ".") : v
        }
        return c
    }

    func problems(_ config: [ConfigEntry]) -> [String] {
        let c = changes(config)
        return config.compactMap { e in
            c[e.meta.key].flatMap { e.meta.problem(with: $0) }.map { "\(ConfigCatalog.label(e.meta.key).title): \($0)" }
        }
    }

    static func replyText(_ r: ConfigReply) -> String {
        guard let key = r.key else {
            if !r.ok { return r.reason.isEmpty ? "Could not save" : "Could not save: \(r.reason)" }
            return r.reason == "nothing changed" ? "Nothing changed" : "Saved"
        }
        let title = ConfigCatalog.label(key).title
        return r.ok ? title : "\(title): \(r.reason == "unknown key" ? "unknown" : "value not allowed")"
    }
}
