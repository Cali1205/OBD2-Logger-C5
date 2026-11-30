import Foundation
import Security

/// The newest logger firmware is the release "firmware-latest" of the (private) repository, built by
/// .github/workflows/firmware.yml. Reading it needs a token with read access to the repository's contents.
enum GitHubFirmware {
    static let repo = "Cali1205/OBD2-Logger-C5"

    struct Release: Equatable {
        let version: String      // the release title is the firmware version, e.g. "1.2.0+def5678"
        let asset: URL           // API address of obd2logger.bin
        let published: Date?
    }

    static func parse(_ json: Data) -> Release? {
        struct Asset: Decodable { let name: String; let url: URL }
        struct R: Decodable { let name: String?; let published_at: String?; let assets: [Asset] }
        guard let r = try? JSONDecoder().decode(R.self, from: json), let version = r.name, !version.isEmpty,
              let bin = r.assets.first(where: { $0.name == "obd2logger.bin" }) else { return nil }
        return Release(version: version, asset: bin.url, published: r.published_at.flatMap { ISO8601DateFormatter().date(from: $0) })
    }

    static func latest(token: String) async throws -> Release {
        let data = try await get(URL(string: "https://api.github.com/repos/\(repo)/releases/tags/firmware-latest")!,
                                 token: token, accept: "application/vnd.github+json")
        guard let r = parse(data) else { throw Failure("The release has no obd2logger.bin.") }
        return r
    }

    static func download(_ r: Release, token: String) async throws -> Data {
        try await get(r.asset, token: token, accept: "application/octet-stream")
    }

    private static func get(_ url: URL, token: String, accept: String) async throws -> Data {
        var q = URLRequest(url: url)
        q.setValue("Bearer \(token)", forHTTPHeaderField: "Authorization")
        q.setValue(accept, forHTTPHeaderField: "Accept")
        let (data, response) = try await URLSession.shared.data(for: q, delegate: DropAuthOnRedirect())
        let code = (response as? HTTPURLResponse)?.statusCode ?? 0
        switch code {
        case 200: return data
        case 401:
            Self.token = nil                   // the next check asks for a new one
            throw Failure("GitHub does not accept the token (expired or mistyped). Tap again to enter a new one.")
        case 403, 404: throw Failure("The token cannot read \(repo), or there is no firmware release yet.")
        default: throw Failure("GitHub answered \(code).")
        }
    }

    /// The file itself comes from a signed storage address that refuses a second authorisation.
    private final class DropAuthOnRedirect: NSObject, URLSessionTaskDelegate {
        func urlSession(_ s: URLSession, task: URLSessionTask, willPerformHTTPRedirection r: HTTPURLResponse,
                        newRequest q: URLRequest) async -> URLRequest? {
            var q = q
            if q.url?.host != task.originalRequest?.url?.host { q.setValue(nil, forHTTPHeaderField: "Authorization") }
            return q
        }
    }

    struct Failure: LocalizedError {
        let errorDescription: String?
        init(_ s: String) { errorDescription = s }
    }

    // MARK: the token, in the keychain

    private static let account = "github-token"

    static var token: String? {
        get {
            var out: CFTypeRef?
            let q: [String: Any] = [kSecClass as String: kSecClassGenericPassword, kSecAttrAccount as String: account,
                                    kSecReturnData as String: true]
            guard SecItemCopyMatching(q as CFDictionary, &out) == errSecSuccess, let d = out as? Data else { return nil }
            return String(data: d, encoding: .utf8)
        }
        set {
            let q: [String: Any] = [kSecClass as String: kSecClassGenericPassword, kSecAttrAccount as String: account]
            SecItemDelete(q as CFDictionary)
            guard let v = newValue?.trimmingCharacters(in: .whitespacesAndNewlines), !v.isEmpty else { return }
            var add = q
            add[kSecValueData as String] = Data(v.utf8)
            add[kSecAttrAccessible as String] = kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly
            SecItemAdd(add as CFDictionary, nil)
        }
    }
}
