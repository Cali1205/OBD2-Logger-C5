/* What the logger told us, and nothing about Bluetooth, so that all message handling is tested in pc_check.
 * LoggerLink feeds it lines and carries out the effects it returns. Main queue only. */
import Foundation
import Observation

@Observable
final class LoggerSession {
    enum Effect: Equatable {
        case send(String)
        case pumpOta
    }

    private(set) var deviceName: String?
    private(set) var firmware: String?
    private(set) var status: LoggerStatus?
    private(set) var statusAt: Date?
    private(set) var signals: SignalStore
    private(set) var summaries: [Summary]                 // newest first
    private(set) var missing: [String: MissReason] = [:]  // value → why the logger got no answer for it lately
    private(set) var config: [ConfigEntry] = []
    private(set) var configLoading = false
    private(set) var configUnsaved = false
    private(set) var replies: [ConfigReply] = []          // the answers to the last save
    private(set) var networks: [WifiNetwork] = []         // what the logger saw on its last WiFi search, strongest first
    private(set) var searchingWifi = false
    private(set) var ota = OtaState.idle
    private(set) var faultScan = FaultScan.idle
    @ObservationIgnored private var scanNo = 0
    private(set) var faultUnits: [FaultUnit] = []         // in the order the logger asked them
    private(set) var log: [String] = []

    @ObservationIgnored private let sniffer: Sniffer
    @ObservationIgnored private let summaryFile: URL
    @ObservationIgnored private let snapshotFile: URL
    @ObservationIgnored private var arrived: [Summary]    // in the order they came
    @ObservationIgnored private var snapshotAt = Date.distantPast
    // this connection only
    @ObservationIgnored private var helloAt: Date?
    @ObservationIgnored private var uptime: Int?
    @ObservationIgnored private var awaitingTime = false
    @ObservationIgnored private var savePending = false
    @ObservationIgnored private var pendingMeta: [String: ConfigMeta] = [:]
    @ObservationIgnored private var incoming: [ConfigEntry] = []
    @ObservationIgnored private var pendingImage: Data?
    @ObservationIgnored private var pacer: OtaPacer?
    @ObservationIgnored private var stopSniffPending = false    // outlives a connection: the logger keeps listening

    init(sniffer: Sniffer, summaryFile: URL = DataLog.summaryFile, snapshotFile: URL = DataLog.snapshotFile) {
        self.sniffer = sniffer
        self.summaryFile = summaryFile
        self.snapshotFile = snapshotFile
        let kept = DataLog.loadSummaries(from: summaryFile)
        arrived = kept
        summaries = Summary.newestFirst(kept)
        signals = SignalStore(snapshot: try? Data(contentsOf: snapshotFile))
    }

    func note(_ s: String) {
        log.append(s)
        if log.count > 200 { log.removeFirst(log.count - 200) }
    }

    // MARK: messages

    func apply(_ line: String, now: Date = Date()) -> [Effect] {
        if line.hasPrefix("c ") {       // a sniffed frame: hundreds a second, not for the log
            if !(stopSniffPending && sniffer.state == .off) { sniffer.ingest(line) }
            return []
        }
        let msg = LoggerMessage.parse(line)
        if case .live = msg {} else { note(line.count > 160 ? String(line.prefix(160)) + "…" : line) }
        switch msg {
        case .hello(let fw, let name):
            firmware = fw; deviceName = name; helloAt = now
            if case .installed = ota { ota = .idle }
            // the phone's clock times the rounds of a drive without WiFi
            awaitingTime = true
            return [.send("time \(Int64(now.timeIntervalSince1970 * 1000))")]
        case .status(let s):
            status = s; statusAt = now; uptime = s.uptime_s
            if s.loggerState == .sniff {
                if stopSniffPending { return [.send("sniff stop")] }
                sniffer.confirm()
            } else {
                stopSniffPending = false
                if sniffer.state == .listening || sniffer.state == .stopping { sniffer.end(reason: nil) }   // not while it starts: the main loop takes a moment
            }
        case .live(let r):
            for f in r.fields { missing[f.name] = nil }
            if r == signals.latestRound { break }       // the last round, sent again after hello
            // that one can be old; the status right before it tells the logger's clock
            let age = uptime.map { Double($0) - Double(r.deviceMs) / 1000 } ?? 0
            signals.add(r, at: now.addingTimeInterval(-max(0, age)))
            if now.timeIntervalSince(snapshotAt) >= 30 { writeSnapshot(now) }
        case .trip, .charge:
            // sent when it ends, and again after every hello from the logger's memory
            let fresh = helloAt.map { now.timeIntervalSince($0) > 10 } ?? true
            if let s = Summary(line: line, now: now, fresh: fresh) { keep(s, line: line, now: now) }
        case .wifi(let n):
            // one name on 2.4 and 5 GHz or from several access points: keep the strongest
            if let i = networks.firstIndex(where: { $0.ssid == n.ssid }) { if n.rssi > networks[i].rssi { networks[i] = n } }
            else { networks.append(n) }
            networks.sort { $0.rssi > $1.rssi }
        case .wifiEnd:
            searchingWifi = false
        case .faultUnit(let u):
            if faultScan == .running { faultUnits.append(u) }
        case .faultCode(let ecu, let code):
            guard faultScan == .running, let i = faultUnits.firstIndex(where: { $0.ecu == ecu }) else { break }
            faultUnits[i].codes.append(code)
            faultUnits[i].codes.sort(by: FaultCode.before)
        case .faultsEnd:
            if faultScan == .running { faultScan = .done(now) }
        case .miss(let m):
            missing.merge(m) { $1 }
        case .meta(let m):
            pendingMeta[m.key] = m
        case .cfg(let key, let value):
            if let m = pendingMeta[key] { incoming.append(ConfigEntry(meta: m, value: value)) }
        case .cfgEnd(let saved):
            config = incoming; configUnsaved = !saved; configLoading = false
        case .otaAt(let n):
            guard pacer != nil else { break }
            pacer!.acknowledge(n)
            ota = pacer!.done ? .verifying : .sending(done: pacer!.acked, total: pacer!.image.count)
            return [.pumpOta]
        case .ok(let text):
            if text.hasPrefix("ota ready"), let image = pendingImage {
                pacer = OtaPacer(image: image, window: Int(text.split(separator: " ").last ?? "") ?? 8192)
                pendingImage = nil
                ota = .sending(done: 0, total: image.count)
                return [.pumpOta]
            } else if text.hasPrefix("ota done") {
                endUpdate(.installed(version: String(text.dropFirst(9))))
            } else if text == "time" {
                awaitingTime = false
            } else if let r = ConfigReply(text, ok: true) {
                replies.append(r)
                if r.key == nil { configUnsaved = false; savePending = false }
            }
        case .err(let text):
            if text.hasPrefix("ota") {
                // "cancelled" answers our own cancel, as does whatever an abandoned update says later
                if ota.busy && text != "ota cancelled" { endUpdate(.failed(String(text.dropFirst(4)))) }
            } else if text.hasPrefix("sniff") {
                sniffer.end(reason: String(text.dropFirst(6)))
            } else if text == "unknown command" && faultScan == .running {
                faultScan = .failed("The logger's firmware cannot read fault codes yet. It needs a logger update.")
            } else if text.hasPrefix("dtc ") {
                if faultScan == .running { faultScan = .failed(String(text.dropFirst(4))) }
            } else if text == "unknown command" && (searchingWifi || awaitingTime) {
                searchingWifi = false             // firmware without the WiFi search or the clock
                awaitingTime = false
            } else if let r = ConfigReply(text, ok: false) {
                replies.append(r)
                if r.key == nil { savePending = false }
            }
        case .sniffLost(let n):
            sniffer.lostFrames(n)
        case .sniffOff(let why):
            stopSniffPending = false
            sniffer.end(reason: why)
        case .unknown:
            break
        }
        return []
    }

    private func keep(_ s: Summary, line: String, now: Date) {
        if let i = arrived.firstIndex(where: { $0.same(as: s) }) {
            guard arrived[i].ended == nil, s.ended != nil else { return }
            arrived[i] = s
            DataLog.replace(s, line: line, arrived: now, in: summaryFile)
        } else {
            arrived.append(s)
            DataLog.keep(line, arrived: s.ended == nil ? nil : now, in: summaryFile)
        }
        summaries = Summary.newestFirst(arrived)
    }

    private func writeSnapshot(_ now: Date) {
        guard !signals.isEmpty, let data = signals.snapshot() else { return }
        snapshotAt = now
        try? FileManager.default.createDirectory(at: snapshotFile.deletingLastPathComponent(), withIntermediateDirectories: true)
        try? data.write(to: snapshotFile, options: .atomic)
    }

    // MARK: the connection

    /// Whatever was waiting for an answer will get none.
    func disconnected(now: Date = Date()) {
        helloAt = nil; uptime = nil; awaitingTime = false
        configLoading = false; pendingMeta = [:]; incoming = []
        searchingWifi = false
        if faultScan == .running { faultScan = .failed("Connection lost while reading") }
        if ota.busy { endUpdate(.failed("Connection lost during the update")) }
        if savePending {
            savePending = false
            replies.append(ConfigReply(key: nil, ok: false, reason: "connection lost"))
        }
        if sniffer.state == .starting || sniffer.state == .stopping { sniffer.end(reason: nil) }
        writeSnapshot(now)
    }

    /// Another logger from now on. The trips belong to the car, they stay.
    func forget() {
        disconnected()
        deviceName = nil; firmware = nil; status = nil; statusAt = nil
        signals = SignalStore(); missing = [:]; config = []; replies = []; networks = []
        ota = .idle
        faultScan = .idle; faultUnits = []
        stopSniffPending = false
        sniffer.end(reason: nil)
        try? FileManager.default.removeItem(at: snapshotFile)
    }

    // MARK: what the app asked for

    func beginWifiSearch() { networks = []; searchingWifi = true }

    /// The number of this scan, for `faultScanTimedOut`.
    @discardableResult func beginFaultScan() -> Int { faultScan = .running; faultUnits = []; scanNo += 1; return scanNo }

    /// The last line of a scan can get lost on the way.
    func faultScanTimedOut(_ no: Int) {
        if no == scanNo && faultScan == .running { faultScan = .failed("The logger stopped answering. Read them again.") }
    }

    func beginConfigLoad() {
        configLoading = true
        pendingMeta = [:]; incoming = []
    }

    /// false: nothing can be sent, and `replies` says so.
    func beginSave(connected: Bool) -> Bool {
        replies = connected ? [] : [ConfigReply(key: nil, ok: false, reason: "not connected")]
        savePending = connected
        return connected
    }

    func startSniffing() {
        stopSniffPending = false
        sniffer.begin()
    }

    /// Without a connection the stop is sent once the logger is back.
    func stopSniffing(connected: Bool) {
        stopSniffPending = true
        sniffer.stopping()
        if !connected { sniffer.end(reason: nil) }
    }

    func beginUpdate(_ image: Data, connected: Bool) -> Bool {
        pacer = nil
        pendingImage = connected ? image : nil
        ota = connected ? .preparing : .failed("Not connected to the logger")
        return connected
    }

    func cancelUpdate() {
        if ota.busy { endUpdate(.cancelled) }
    }

    /// The next piece of the image to write, nil while the window is full or nothing is left.
    func nextOtaPiece(maxChunk: Int) -> Data? { pacer?.next(maxChunk: maxChunk) }

    private func endUpdate(_ state: OtaState) {
        pacer = nil; pendingImage = nil
        ota = state
    }
}
