/* Logic for forwarding logger uploads over the phone's internet (PROTOCOL.md, "Upload through the phone").
 * Free of URLSession, Keychain and UIKit so pc_check can test all of it. */
import Foundation
#if canImport(FoundationNetworking)
import FoundationNetworking
#endif

enum UploadKind: String, CaseIterable, Identifiable {
    case influx
    case jolt

    var id: String { rawValue }
    var configKey: String { rawValue == "influx" ? "influx_url" : "jolt_url" }
    var title: String { rawValue == "influx" ? "InfluxDB" : "jolt" }
}

struct UploadRequest: Equatable {
    let id: Int
    let kind: UploadKind
    let url: URL
    let body: Data
}

/// Scheme, host and effective port of a server URL, compared case-insensitively.
struct UploadOrigin: Equatable {
    let scheme: String
    let host: String
    let port: Int?

    init?(url: String) {
        guard let c = URLComponents(string: url.trimmingCharacters(in: .whitespaces)) else { return nil }
        self.init(components: c)
    }

    init?(url: URL) {
        guard let c = URLComponents(url: url, resolvingAgainstBaseURL: false) else { return nil }
        self.init(components: c)
    }

    private init?(components c: URLComponents) {
        guard let scheme = c.scheme?.lowercased(), !scheme.isEmpty,
              let host = c.host?.lowercased(), !host.isEmpty else { return nil }
        self.scheme = scheme
        self.host = host
        self.port = c.port ?? (scheme == "https" ? 443 : scheme == "http" ? 80 : nil)
    }

    static func sameServer(_ a: String, _ b: String) -> Bool {
        guard let oa = UploadOrigin(url: a), let ob = UploadOrigin(url: b) else { return false }
        return oa == ob
    }

    static func sameServer(_ url: URL, _ server: String) -> Bool {
        guard let oa = UploadOrigin(url: url), let ob = UploadOrigin(url: server) else { return false }
        return oa == ob
    }

    /// iOS App Transport Security blocks plain HTTP unless explicitly bypassed.
    static func isInsecure(_ url: String) -> Bool {
        UploadOrigin(url: url)?.scheme == "http"
    }
}

/// Collects `up` / `+` / `up-end` lines from the logger into complete upload requests.
struct UploadAssembler {
    static let maxBodyBytes = 64 * 1024

    enum Result: Equatable {
        case none
        case request(UploadRequest)
        case error(id: Int, text: String)
    }

    private struct Pending {
        let id: Int
        let kind: UploadKind
        let url: URL
        var body = Data()
        var overflow = false
    }

    private var pending: Pending?

    static func handles(_ line: String) -> Bool {
        line.hasPrefix("up ") || line.hasPrefix("+") || line.hasPrefix("up-end ")
    }

    mutating func reset() { pending = nil }

    mutating func feed(_ line: String) -> Result {
        if line.hasPrefix("up ") {
            let parts = line.dropFirst(3).split(separator: " ", maxSplits: 2)
            guard parts.count == 3,
                  let id = Int(parts[0]),
                  let kind = UploadKind(rawValue: String(parts[1])),
                  let url = URL(string: String(parts[2])),
                  UploadOrigin(url: url) != nil else {
                pending = nil
                return .none
            }
            pending = Pending(id: id, kind: kind, url: url)
            return .none
        }
        if line.hasPrefix("+") {
            guard var p = pending else { return .none }
            let payload = line.dropFirst()
            let added = payload.utf8.count + 1   // trailing '\n'
            if !p.overflow && p.body.count + added <= Self.maxBodyBytes {
                p.body.append(contentsOf: payload.utf8)
                p.body.append(0x0A)
            } else {
                p.overflow = true
            }
            pending = p
            return .none
        }
        if line.hasPrefix("up-end ") {
            guard let p = pending else { return .none }
            let parts = line.dropFirst(7).split(separator: " ")
            guard parts.count == 2, let id = Int(parts[0]), let expected = Int(parts[1]) else {
                pending = nil
                return .none
            }
            guard id == p.id else { return .none }
            pending = nil
            if p.overflow || p.body.count != expected {
                return .error(id: p.id, text: "incomplete")
            }
            return .request(UploadRequest(id: p.id, kind: p.kind, url: p.url, body: p.body))
        }
        return .none
    }
}

enum PhoneUploadProtocol {
    static let maxAnswerBytes = 90
    static let maxReplyLineBytes = 199   // strictly below 200 bytes

    enum BuildError: Error, Equatable {
        case otherServer
    }

    static func relayCommand(enabled: Bool, servers: [UploadKind: String], joltRejected: Bool) -> String {
        guard enabled else { return "relay" }
        let offered = UploadKind.allCases.filter { kind in
            guard let server = servers[kind], let origin = UploadOrigin(url: server) else { return false }
            if origin.scheme != "https" { return false }
            if kind == .jolt && joltRejected { return false }
            return true
        }
        return offered.isEmpty ? "relay" : "relay " + offered.map(\.rawValue).joined(separator: " ")
    }

    static func buildRequest(_ req: UploadRequest, server: String, token: String, timeout: TimeInterval = 15) -> Result<URLRequest, BuildError> {
        guard UploadOrigin.sameServer(req.url, server) else { return .failure(.otherServer) }
        var r = URLRequest(url: req.url, cachePolicy: .reloadIgnoringLocalAndRemoteCacheData, timeoutInterval: timeout)
        r.httpMethod = "POST"
        switch req.kind {
        case .influx:
            r.setValue("text/plain; charset=utf-8", forHTTPHeaderField: "Content-Type")
            if !token.isEmpty { r.setValue("Bearer \(token)", forHTTPHeaderField: "Authorization") }
            r.httpBody = req.body
        case .jolt:
            r.setValue("application/json", forHTTPHeaderField: "Content-Type")
            r.httpBody = injectJoltToken(req.body, token: token)
        }
        return .success(r)
    }

    /// Replaces only the first `"token":""` occurrence with the JSON-escaped token.
    static func injectJoltToken(_ body: Data, token: String) -> Data {
        let needle = Data(#""token":"""#.utf8)
        guard let range = body.range(of: needle) else { return body }
        let escaped = jsonEscape(token)
        let replacement = Data(("\"token\":\"" + escaped + "\"").utf8)
        var out = Data()
        out.reserveCapacity(body.count - needle.count + replacement.count)
        out.append(body[..<range.lowerBound])
        out.append(replacement)
        out.append(body[range.upperBound...])
        return out
    }

    static func jsonEscape(_ s: String) -> String {
        var out = ""
        out.reserveCapacity(s.utf8.count)
        for scalar in s.unicodeScalars {
            switch scalar.value {
            case 0x22: out += #"\""#
            case 0x5C: out += #"\\"#
            case 0x08: out += #"\b"#
            case 0x0C: out += #"\f"#
            case 0x0A: out += #"\n"#
            case 0x0D: out += #"\r"#
            case 0x09: out += #"\t"#
            case 0x00..<0x20: out += String(format: "\\u%04x", scalar.value)
            default: out.unicodeScalars.append(scalar)
            }
        }
        return out
    }

    /// Strips any secret occurrence, turns line breaks and control characters into blanks, and truncates to
    /// at most 90 UTF-8 bytes without cutting a character while keeping the whole line below 200 bytes.
    static func formatReply(id: Int, status: Int, text: String, redact: String = "") -> String {
        var clean = redact.isEmpty ? text : text.replacingOccurrences(of: redact, with: "***")
        if !redact.isEmpty {
            let escaped = jsonEscape(redact)
            if escaped != redact { clean = clean.replacingOccurrences(of: escaped, with: "***") }
        }
        var scalars = String.UnicodeScalarView()
        scalars.reserveCapacity(clean.unicodeScalars.count)
        for s in clean.unicodeScalars {
            if s.value < 0x20 || s.value == 0x7F || (s.value >= 0x80 && s.value <= 0x9F) {
                scalars.append(Unicode.Scalar(0x20)!)
            } else {
                scalars.append(s)
            }
        }
        let sanitized = String(scalars).trimmingCharacters(in: .whitespaces)
        let prefix = "up \(id) \(status) "
        let budget = max(0, min(maxAnswerBytes, maxReplyLineBytes - prefix.utf8.count))
        let clipped = truncateUTF8(sanitized, maxBytes: budget)
        return clipped.isEmpty ? "up \(id) \(status)" : prefix + clipped
    }

    /// Redacts any secret from a local error string shown in the UI.
    static func sanitizeError(_ text: String, redact: String) -> String {
        guard !redact.isEmpty else { return text }
        var out = text.replacingOccurrences(of: redact, with: "***")
        let escaped = jsonEscape(redact)
        if escaped != redact { out = out.replacingOccurrences(of: escaped, with: "***") }
        return out
    }

    static func truncateUTF8(_ s: String, maxBytes: Int) -> String {
        var out = ""
        var used = 0
        for ch in s {
            let n = ch.utf8.count
            if used + n > maxBytes { break }
            out.append(ch)
            used += n
        }
        return out
    }
}
