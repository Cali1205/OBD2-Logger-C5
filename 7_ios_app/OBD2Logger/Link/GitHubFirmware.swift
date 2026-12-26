import Foundation

/// The newest logger firmware is the release "firmware-latest" of the public repository, built by
/// .github/workflows/firmware.yml; "firmware-beta" is the newest test version. No account needed: GitHub allows
/// 60 such requests an hour per address.
enum GitHubFirmware {
    static let betaKey = "firmware_beta"     // in UserDefaults: offer test versions too
    static let repo = "Cali1205/OBD2-Logger-C5"

    struct Release: Equatable {
        let version: String      // the release title is the firmware version, e.g. "1.2.0+def5678"
        let asset: URL           // download address of obd2logger.bin
        let published: Date?
        let test: Bool           // a prerelease
    }

    static func parse(_ json: Data) -> Release? {
        struct Asset: Decodable { let name: String; let browser_download_url: URL }
        struct R: Decodable { let name: String?; let published_at: String?; let prerelease: Bool?; let assets: [Asset] }
        guard let r = try? JSONDecoder().decode(R.self, from: json), let version = r.name, !version.isEmpty,
              let bin = r.assets.first(where: { $0.name == "obd2logger.bin" }) else { return nil }
        return Release(version: version, asset: bin.browser_download_url,
                       published: r.published_at.flatMap { ISO8601DateFormatter().date(from: $0) }, test: r.prerelease ?? false)
    }

    /// With test versions switched on, the one of the two that was published last.
    static func latest() async throws -> Release {
        let stable = try await release("firmware-latest")
        guard UserDefaults.standard.bool(forKey: betaKey), let test = try? await release("firmware-beta") else { return stable }
        return newest(stable, test)
    }

    static func newest(_ a: Release, _ b: Release) -> Release {
        (b.published ?? .distantPast) > (a.published ?? .distantPast) ? b : a
    }

    private static func release(_ tag: String) async throws -> Release {
        guard let r = parse(try await get(URL(string: "https://api.github.com/repos/\(repo)/releases/tags/\(tag)")!)) else {
            throw Failure("The release has no obd2logger.bin.")
        }
        return r
    }

    static func download(_ r: Release) async throws -> Data { try await get(r.asset) }

    private static func get(_ url: URL) async throws -> Data {
        let (data, response) = try await URLSession.shared.data(from: url)
        let code = (response as? HTTPURLResponse)?.statusCode ?? 0
        switch code {
        case 200: return data
        case 404: throw Failure("There is no firmware release on GitHub yet.")
        case 403, 429: throw Failure("GitHub is limiting requests from this network. Try again in an hour.")
        default: throw Failure("GitHub answered \(code).")
        }
    }

    struct Failure: LocalizedError {
        let errorDescription: String?
        init(_ s: String) { errorDescription = s }
    }
}
