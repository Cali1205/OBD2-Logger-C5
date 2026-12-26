/* Sends logger upload requests over the phone's internet while driving (PROTOCOL.md, "Upload through the phone").
 * Owned by LoggerLink. All observable state is touched on the main queue. */
import Foundation
import Observation
#if canImport(FoundationNetworking)
import FoundationNetworking
#endif
#if canImport(UIKit)
import UIKit
#endif

@Observable
final class PhoneUploader: NSObject, URLSessionTaskDelegate {
    private static let enabledKey = "phoneUpload.enabled"
    private static func serverKey(_ kind: UploadKind) -> String { "phoneUpload.server.\(kind.rawValue)" }

    var enabled: Bool = UserDefaults.standard.bool(forKey: enabledKey) {
        didSet {
            UserDefaults.standard.set(enabled, forKey: Self.enabledKey)
            if oldValue != enabled { onRelayChanged?() }
        }
    }

    private(set) var servers: [UploadKind: String] = [:]
    private(set) var tokenSaved: [UploadKind: Bool] = [:]
    private(set) var lastSuccess: [UploadKind: Date] = [:]
    private(set) var lastError: [UploadKind: String] = [:]
    /// jolt did not know the token: not offered again before a new one is entered, also after a restart of the app.
    private(set) var joltRejected = UserDefaults.standard.bool(forKey: "phoneUpload.joltRejected") {
        didSet { UserDefaults.standard.set(joltRejected, forKey: "phoneUpload.joltRejected") }
    }

    @ObservationIgnored var onReply: ((String) -> Void)?
    @ObservationIgnored var onRelayChanged: (() -> Void)?

    @ObservationIgnored private var assembler = UploadAssembler()
    @ObservationIgnored private var generation = 0
    @ObservationIgnored private var activeTask: URLSessionDataTask?
    #if canImport(UIKit)
    @ObservationIgnored private var activeBgTask: UIBackgroundTaskIdentifier = .invalid
    #endif

    @ObservationIgnored private let config: URLSessionConfiguration
    @ObservationIgnored private lazy var session: URLSession = {
        config.timeoutIntervalForRequest = 15
        config.timeoutIntervalForResource = 15
        config.urlCache = nil
        config.requestCachePolicy = .reloadIgnoringLocalAndRemoteCacheData
        config.httpCookieStorage = nil
        config.httpShouldSetCookies = false
        return URLSession(configuration: config, delegate: self, delegateQueue: nil)
    }()

    init(config: URLSessionConfiguration = .ephemeral) {      // pc_check puts a server of its own in
        self.config = config
        super.init()
        for kind in UploadKind.allCases {
            if let s = UserDefaults.standard.string(forKey: Self.serverKey(kind)), !s.isEmpty {
                servers[kind] = s
            }
            if let t = Keychain.get(kind.rawValue), !t.isEmpty {
                tokenSaved[kind] = true
            }
        }
    }

    // MARK: settings

    func relayCommand() -> String {
        // the tokens stay behind when the iPhone's backup moves to another one, the servers do not
        PhoneUploadProtocol.relayCommand(enabled: enabled, servers: servers, joltRejected: joltRejected || tokenSaved[.jolt] != true)
    }

    func host(of kind: UploadKind) -> String? {
        servers[kind].flatMap(UploadOrigin.init(url:))?.host
    }

    func needsReenter(kind: UploadKind, loggerURL: String?) -> Bool {
        guard let stored = servers[kind], !stored.isEmpty,
              let loggerURL, !loggerURL.isEmpty else { return false }
        return !UploadOrigin.sameServer(stored, loggerURL)
    }

    func save(kind: UploadKind, server: String, token: String) {
        let trimmed = server.trimmingCharacters(in: .whitespacesAndNewlines)
        guard UploadOrigin(url: trimmed) != nil else { return }
        let token = token.trimmingCharacters(in: .whitespacesAndNewlines)      // pasted
        guard Keychain.set(token, for: kind.rawValue) else {      // the old token stays with the old server
            lastError[kind] = "The iPhone could not save the token. Enter it again."
            return
        }
        UserDefaults.standard.set(trimmed, forKey: Self.serverKey(kind))
        servers[kind] = trimmed
        tokenSaved[kind] = !token.isEmpty
        if kind == .jolt { joltRejected = false }
        lastError[kind] = nil
        onRelayChanged?()
    }

    func remove(kind: UploadKind) {
        UserDefaults.standard.removeObject(forKey: Self.serverKey(kind))
        servers[kind] = nil
        Keychain.remove(kind.rawValue)
        tokenSaved[kind] = false
        if kind == .jolt { joltRejected = false }
        lastError[kind] = nil
        onRelayChanged?()
    }

    // MARK: logger lines

    func handle(_ line: String) {
        if line.hasPrefix("up ") { cancelActive() }
        switch assembler.feed(line) {
        case .none:
            break
        case .error(let id, let text):
            onReply?(PhoneUploadProtocol.formatReply(id: id, status: -2, text: text))
        case .request(let req):
            send(req)
        }
    }

    func disconnected() {
        assembler.reset()
        cancelActive()
    }

    // MARK: networking

    private func send(_ req: UploadRequest) {
        guard enabled, let server = servers[req.kind] else {
            onReply?(PhoneUploadProtocol.formatReply(id: req.id, status: -2, text: enabled ? "other server" : "switched off"))
            return
        }
        let token = Keychain.get(req.kind.rawValue) ?? ""
        guard let urlRequest = PhoneUploadProtocol.buildRequest(req, server: server, token: token) else {
            lastError[req.kind] = "Server differs from the saved token."
            onReply?(PhoneUploadProtocol.formatReply(id: req.id, status: -2, text: "other server"))
            return
        }

        cancelActive()
        generation += 1
        let gen = generation
        beginBackgroundTask(for: gen)

        let task = session.dataTask(with: urlRequest) { [weak self] data, response, error in
            DispatchQueue.main.async {
                guard let self, self.generation == gen else { return }
                self.activeTask = nil
                self.finish(req: req, token: token, data: data, response: response, error: error)
                self.endBackgroundTask()
            }
        }
        activeTask = task
        task.resume()
    }

    private func finish(req: UploadRequest, token: String, data: Data?, response: URLResponse?, error: Error?) {
        if let error {
            let reason = PhoneUploadProtocol.sanitizeError(error.localizedDescription, redact: token)
            lastError[req.kind] = reason
            onReply?(PhoneUploadProtocol.formatReply(id: req.id, status: -1, text: reason, redact: token))
            return
        }
        guard let http = response as? HTTPURLResponse else {
            lastError[req.kind] = "No HTTP response"
            onReply?(PhoneUploadProtocol.formatReply(id: req.id, status: -1, text: "no response", redact: token))
            return
        }
        let code = http.statusCode
        // the logger decides by the words "partial write": they must not fall behind the 90 bytes it gets
        let said = String(decoding: data ?? Data(), as: UTF8.self)
        let snippet = String(said[(said.range(of: "partial write")?.lowerBound ?? said.startIndex)...].prefix(512))
        if (200..<300).contains(code) {
            lastSuccess[req.kind] = Date()
            lastError[req.kind] = nil
        } else if req.kind == .jolt && code == 401 {
            joltRejected = true
            lastError[.jolt] = "Token rejected (HTTP 401). Enter a new token to resume."
            onRelayChanged?()
        } else {
            let clean = PhoneUploadProtocol.sanitizeError(snippet, redact: token).trimmingCharacters(in: .whitespacesAndNewlines)
            lastError[req.kind] = clean.isEmpty ? "HTTP \(code)" : String("HTTP \(code): \(clean)".prefix(120))
        }
        onReply?(PhoneUploadProtocol.formatReply(id: req.id, status: code, text: snippet, redact: token))
    }

    private func cancelActive() {
        generation += 1
        activeTask?.cancel()
        activeTask = nil
        endBackgroundTask()
    }

    private func beginBackgroundTask(for gen: Int) {
        #if canImport(UIKit)
        endBackgroundTask()
        MainActor.assumeIsolated {
            let task = UIApplication.shared.beginBackgroundTask(withName: "phone-upload") { [weak self] in
                guard let self, self.generation == gen else { return }      // else ended, and the next one is running
                self.cancelActive()
            }
            self.activeBgTask = task
        }
        #endif
    }

    private func endBackgroundTask() {
        #if canImport(UIKit)
        MainActor.assumeIsolated {
            guard activeBgTask != .invalid else { return }
            let task = activeBgTask
            activeBgTask = .invalid
            UIApplication.shared.endBackgroundTask(task)
        }
        #endif
    }

    // MARK: URLSessionTaskDelegate

    func urlSession(_ session: URLSession, task: URLSessionTask, willPerformHTTPRedirection response: HTTPURLResponse,
                    newRequest request: URLRequest, completionHandler: @escaping (URLRequest?) -> Void) {
        // Followed, a POST becomes a GET without the data, and a sign-in page's 200 would pass for "stored".
        completionHandler(nil)
    }
}
