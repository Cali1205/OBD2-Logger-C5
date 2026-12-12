/* The one connection to the logger, owned by the app (not by a view), as Apple recommends for CoreBluetooth.
 * All delegate callbacks arrive on the main queue, so the observable state is only touched there. */
import CoreBluetooth
import CryptoKit
import Foundation
import Observation

enum LoggerUUID {
    static let service = CBUUID(string: "0BD20001-C5A1-4E2B-9F6D-3A7C1E0B5D01")
    static let rx = CBUUID(string: "0BD20002-C5A1-4E2B-9F6D-3A7C1E0B5D01")
    static let tx = CBUUID(string: "0BD20003-C5A1-4E2B-9F6D-3A7C1E0B5D01")
    static let ota = CBUUID(string: "0BD20004-C5A1-4E2B-9F6D-3A7C1E0B5D01")
    /// Car2X build only: every received frame, in the format of V2X2MAP's receiver (so its V2X Map app works too)
    static let car2xService = CBUUID(string: "B6E57E90-12D8-4A47-9B21-3F0000000001")
    static let car2xStream = CBUUID(string: "B6E57E90-12D8-4A47-9B21-3F0000000002")
}

struct FoundLogger: Identifiable, Equatable {
    let id: UUID
    var name: String
    var rssi: Int
}

struct ConfigEntry: Identifiable, Equatable {
    var meta: ConfigMeta
    var value: String
    var id: String { meta.key }
}

struct HistoryPoint: Identifiable {
    let date: Date
    let value: Double
    var id: Date { date }
}

@Observable
final class LoggerLink: NSObject {
    enum Phase: Equatable {
        case bluetoothOff, unauthorized, idle, scanning, connecting, pairing, ready
        case failed(String)
    }

    // what the views show
    private(set) var phase: Phase = .idle
    private(set) var found: [FoundLogger] = []
    private(set) var deviceName: String?
    private(set) var firmware: String?
    private(set) var status: LoggerStatus?
    private(set) var statusAt: Date?
    private(set) var latest: Reading?
    private(set) var latestAt: Date?
    private(set) var history: [String: [HistoryPoint]] = [:]
    private(set) var summaries: [Summary] = DataLog.loadSummaries()
    private(set) var missing: [String: String] = [:]   // value → why the logger got no answer for it lately
    private(set) var config: [ConfigEntry] = []
    private(set) var configLoading = false
    private(set) var configUnsaved = false
    private(set) var replies: [String] = []          // ok/err lines of the last config action
    private(set) var networks: [WifiNetwork] = []    // what the logger saw on its last WiFi search, strongest first
    private(set) var searchingWifi = false
    @ObservationIgnored private var awaitingTime = false
    private(set) var otaProgress: Double?
    private(set) var otaMessage: String?
    private(set) var log: [String] = []
    let sniffer = Sniffer()
    let car2x = Car2X()
    private(set) var hasCar2X = false      // the logger runs the Car2X build: the app shows its tab

    var knownDevice: UUID? {
        get { UserDefaults.standard.string(forKey: "logger.device").flatMap(UUID.init) }
        set { UserDefaults.standard.set(newValue?.uuidString, forKey: "logger.device") }
    }

    @ObservationIgnored private var central: CBCentralManager!
    @ObservationIgnored private var peripheral: CBPeripheral?
    @ObservationIgnored private var rx: CBCharacteristic?
    @ObservationIgnored private var tx: CBCharacteristic?
    @ObservationIgnored private var otaChar: CBCharacteristic?
    @ObservationIgnored private var car2xChar: CBCharacteristic?
    @ObservationIgnored private var assembler = LineAssembler()
    @ObservationIgnored private var pendingMeta: [String: ConfigMeta] = [:]
    @ObservationIgnored private var configDraft: [ConfigEntry] = []
    @ObservationIgnored private var pacer: OtaPacer?
    @ObservationIgnored private var userDisconnected = false
    @ObservationIgnored let dataLog = DataLog()
    private let historySpan: TimeInterval = 30 * 60

    override init() {
        super.init()
        central = CBCentralManager(delegate: self, queue: nil)
    }

    // MARK: actions

    func startScan() {
        guard central.state == .poweredOn else { return }
        found.removeAll()
        phase = .scanning
        central.scanForPeripherals(withServices: [LoggerUUID.service], options: [CBCentralManagerScanOptionAllowDuplicatesKey: true])
    }

    func stopScan() {
        central.stopScan()
        if phase == .scanning { phase = .idle }
    }

    func connect(_ id: UUID) {
        guard let p = central.retrievePeripherals(withIdentifiers: [id]).first else { startScan(); return }
        central.stopScan()
        knownDevice = id
        userDisconnected = false
        attach(p)
    }

    func disconnect() {
        userDisconnected = true
        if let p = peripheral { central.cancelPeripheralConnection(p) }
    }

    func forget() {
        disconnect()
        knownDevice = nil
        peripheral = nil
        deviceName = nil; firmware = nil; status = nil; latest = nil
        config = []; history = [:]; missing = [:]   // the trips belong to the car, they stay
        hasCar2X = false; car2x.clear()
        phase = .idle
    }

    func send(_ command: String) {
        guard let p = peripheral, let rx, phase == .ready else { return }
        p.writeValue(Data((command + "\n").utf8), for: rx, type: .withResponse)
        note("→ " + (command.hasPrefix("set ") ? String(command.prefix { $0 != "=" }) + "=…" : command))   // values may be secrets
    }

    func refreshStatus() { send("status") }

    func searchWifi() {
        guard phase == .ready else { return }
        networks = []; searchingWifi = true
        send("wifi scan")
    }
    func uploadNow() { send("upload") }
    func reboot() { send("reboot") }

    /// The logger stops reading the car and passes on what another tester (OBDeleven …) says on the bus.
    func startSniffing() {
        guard phase == .ready else { return }
        sniffer.begin()
        send("sniff start")
    }

    func stopSniffing() {
        sniffer.stopping()
        if phase == .ready { send("sniff stop") } else { sniffer.end(reason: nil) }
    }

    func loadConfig() {
        guard phase == .ready else { return }
        configLoading = true
        configDraft = []; pendingMeta = [:]
        send("config")
    }

    /// Sends only what changed, then saves on the card. The logger answers each line with ok/err.
    func apply(changes: [String: String]) {
        replies = []
        for (key, value) in changes.sorted(by: { $0.key < $1.key }) { send("set \(key)=\(value)") }
        send("save")
    }

    func startUpdate(image: Data) {
        let sha = SHA256.hash(data: image).map { String(format: "%02x", $0) }.joined()
        otaProgress = 0
        otaMessage = "Logger is preparing the update …"
        pacer = nil
        send("ota begin \(image.count) \(sha)")
        pendingImage = image
    }

    func cancelUpdate() {
        send("ota cancel")
        pacer = nil; pendingImage = nil
        otaProgress = nil; otaMessage = "Cancelled"
    }

    @ObservationIgnored private var pendingImage: Data?

    // MARK: internals

    private func attach(_ p: CBPeripheral) {
        peripheral = p
        p.delegate = self
        phase = .connecting
        assembler.reset()
        central.connect(p, options: nil)   // a pending connect never times out: it completes when the car is in range
    }

    private func note(_ s: String) {
        log.append(s)
        if log.count > 200 { log.removeFirst(log.count - 200) }
    }

    private func handle(_ line: String) {
        if line.hasPrefix("c ") { sniffer.ingest(line); return }     // a sniffed frame: hundreds a second, not for the log
        if line.hasPrefix("v2x own ") { car2x.own(String(line.dropFirst(8))); return }   // every 10 s while driving
        dataLog.record(line)
        let msg = LoggerMessage.parse(line)
        switch msg {
        case .live: break
        default: note(line.count > 160 ? String(line.prefix(160)) + "…" : line)
        }
        switch msg {
        case .hello(let fw, let name):
            firmware = fw; deviceName = name
        case .status(let s):
            status = s; statusAt = Date()
            if s.state == "sniff" { sniffer.confirm() }
            else if sniffer.state == .listening || sniffer.state == .stopping { sniffer.end(reason: nil) }   // not while it starts: the main loop takes a moment
        case .live(let r):
            latest = r; latestAt = Date()
            remember(r)
            for f in r.fields { missing[f.name] = nil }
        case .trip, .charge:
            // sent when it ends, and again on every connect from the logger's memory
            let now = Date()
            if let s = Summary(line: line, now: now), !summaries.contains(where: { $0.same(as: s) }) {
                summaries.append(s)
                summaries.sort { $0.received > $1.received }
                DataLog.keep(line, arrived: now)
            }
        case .wifi(let n):
            // one name on 2.4 and 5 GHz or from several access points: keep the strongest
            if let i = networks.firstIndex(where: { $0.ssid == n.ssid }) { if n.rssi > networks[i].rssi { networks[i] = n } }
            else { networks.append(n) }
            networks.sort { $0.rssi > $1.rssi }
        case .wifiEnd:
            searchingWifi = false
        case .miss(let m):
            missing.merge(m) { $1 }
        case .meta(let m):
            pendingMeta[m.key] = m
        case .cfg(let key, let value):
            if let m = pendingMeta[key] { configDraft.append(ConfigEntry(meta: m, value: value)) }
        case .cfgEnd(let saved):
            config = configDraft; configUnsaved = !saved; configLoading = false
        case .otaAt(let n):
            pacer?.acknowledge(n)
            if let p = pacer {
                otaProgress = p.progress
                otaMessage = "Sending \(n / 1024) of \(p.image.count / 1024) KB"
            }
            pumpOta()
        case .ok(let text):
            if text.hasPrefix("ota ready"), let image = pendingImage {
                let window = Int(text.split(separator: " ").last ?? "") ?? 8192
                pacer = OtaPacer(image: image, window: window)
                pendingImage = nil
                otaMessage = "Sending …"
                pumpOta()
            } else if text.hasPrefix("ota done") {
                pacer = nil; otaProgress = 1
                otaMessage = "Update sent (\(text.dropFirst(9))). Restarting starts the new version."
            } else if text == "time" {
                awaitingTime = false
            } else if text.hasPrefix("set ") || text.hasPrefix("save") {
                replies.append("ok " + text)
                if text.hasPrefix("save") { configUnsaved = false }
            }
        case .err(let text):
            if text.hasPrefix("ota") {
                pacer = nil; pendingImage = nil; otaProgress = nil
                otaMessage = "Fehler: " + text.dropFirst(4)
            } else if text.hasPrefix("sniff") {
                sniffer.end(reason: String(text.dropFirst(6)))
            } else if text == "unknown command" && (searchingWifi || awaitingTime) {
                searchingWifi = false             // firmware without the WiFi search or the clock
                awaitingTime = false
            } else {
                replies.append("err " + text)
            }
        case .sniffLost(let n):
            sniffer.lostFrames(n)
        case .sniffOff(let why):
            sniffer.end(reason: why)
        case .unknown:
            break
        }
    }

    private func remember(_ r: Reading) {
        let now = Date(), cutoff = now.addingTimeInterval(-historySpan)
        for f in r.fields {
            var h = history[f.name, default: []]
            h.append(HistoryPoint(date: now, value: f.value))
            if let first = h.first, first.date < cutoff { h.removeAll { $0.date < cutoff } }
            history[f.name] = h
        }
    }

    private func pumpOta() {
        guard let p = peripheral, let ch = otaChar, pacer != nil else { return }
        let chunk = p.maximumWriteValueLength(for: .withoutResponse)
        while p.canSendWriteWithoutResponse, let piece = pacer?.next(maxChunk: chunk) {
            p.writeValue(piece, for: ch, type: .withoutResponse)
        }
    }
}

// MARK: - CBCentralManagerDelegate

extension LoggerLink: CBCentralManagerDelegate {
    func centralManagerDidUpdateState(_ c: CBCentralManager) {
        switch c.state {
        case .poweredOn:
            if let id = knownDevice, peripheral == nil { connect(id) }
            else if peripheral == nil { phase = .idle }
        case .unauthorized: phase = .unauthorized
        default: phase = .bluetoothOff
        }
    }

    func centralManager(_ c: CBCentralManager, didDiscover p: CBPeripheral, advertisementData ad: [String: Any], rssi: NSNumber) {
        let name = (ad[CBAdvertisementDataLocalNameKey] as? String) ?? p.name ?? "OBD2-Logger"
        if let i = found.firstIndex(where: { $0.id == p.identifier }) {
            found[i].rssi = rssi.intValue; found[i].name = name
        } else {
            found.append(FoundLogger(id: p.identifier, name: name, rssi: rssi.intValue))
        }
    }

    func centralManager(_ c: CBCentralManager, didConnect p: CBPeripheral) {
        phase = .pairing
        p.discoverServices([LoggerUUID.service, LoggerUUID.car2xService])
    }

    func centralManager(_ c: CBCentralManager, didFailToConnect p: CBPeripheral, error: Error?) {
        phase = .failed(error?.localizedDescription ?? "Connection failed")
        if !userDisconnected { attach(p) }
    }

    func centralManager(_ c: CBCentralManager, didDisconnectPeripheral p: CBPeripheral, error: Error?) {
        rx = nil; tx = nil; otaChar = nil; car2xChar = nil
        car2x.resetStream()
        if pacer != nil || pendingImage != nil { pacer = nil; pendingImage = nil; otaProgress = nil; otaMessage = "Connection lost during the update" }
        if userDisconnected { phase = .idle; return }
        // the logger sleeps when the car is off: wait for it to come back
        attach(p)
    }
}

// MARK: - CBPeripheralDelegate

extension LoggerLink: CBPeripheralDelegate {
    func peripheral(_ p: CBPeripheral, didDiscoverServices error: Error?) {
        guard let s = p.services?.first(where: { $0.uuid == LoggerUUID.service }) else {
            phase = .failed("No logger service found"); return
        }
        if let v = p.services?.first(where: { $0.uuid == LoggerUUID.car2xService }) {
            p.discoverCharacteristics([LoggerUUID.car2xStream], for: v)
        } else {
            hasCar2X = false
        }
        p.discoverCharacteristics([LoggerUUID.rx, LoggerUUID.tx, LoggerUUID.ota], for: s)
    }

    func peripheral(_ p: CBPeripheral, didDiscoverCharacteristicsFor s: CBService, error: Error?) {
        if s.uuid == LoggerUUID.car2xService {
            car2xChar = s.characteristics?.first { $0.uuid == LoggerUUID.car2xStream }
            hasCar2X = car2xChar != nil
            if let car2xChar, tx?.isNotifying == true { p.setNotifyValue(true, for: car2xChar) }   // else once paired
            return
        }
        for ch in s.characteristics ?? [] {
            switch ch.uuid {
            case LoggerUUID.rx: rx = ch
            case LoggerUUID.tx: tx = ch
            case LoggerUUID.ota: otaChar = ch
            default: break
            }
        }
        guard let tx else { phase = .failed("Logger-Firmware zu alt"); return }
        // The read is protected: on first contact iOS pairs here and asks for the PIN.
        p.readValue(for: tx)
    }

    func peripheral(_ p: CBPeripheral, didUpdateValueFor ch: CBCharacteristic, error: Error?) {
        if ch.uuid == LoggerUUID.car2xStream { car2x.feed(ch.value ?? Data()); return }
        guard ch.uuid == LoggerUUID.tx else { return }
        if let error {
            let e = error as NSError
            if e.domain == CBATTErrorDomain,
               e.code == CBATTError.insufficientAuthentication.rawValue || e.code == CBATTError.insufficientEncryption.rawValue {
                phase = .failed("Pairing failed. Check the PIN; pairing only works during the first 5 minutes after plugging the logger in.")
            } else {
                phase = .failed(error.localizedDescription)
            }
            return
        }
        if !ch.isNotifying {
            p.setNotifyValue(true, for: ch)      // the answer to our read: paired, now subscribe
            return
        }
        for line in assembler.feed(ch.value ?? Data()) { handle(line) }
    }

    func peripheral(_ p: CBPeripheral, didUpdateNotificationStateFor ch: CBCharacteristic, error: Error?) {
        guard ch.uuid == LoggerUUID.tx else { return }
        if let error { phase = .failed(error.localizedDescription); return }
        if ch.isNotifying {
            phase = .ready
            knownDevice = p.identifier
            if let car2xChar { p.setNotifyValue(true, for: car2xChar) }   // paired now: the logger sends frames only then
            send("hello")
            // the phone's clock times the rounds of a drive without WiFi
            awaitingTime = true
            send("time \(Int64(Date().timeIntervalSince1970 * 1000))")
        }
    }

    func peripheral(_ p: CBPeripheral, didWriteValueFor ch: CBCharacteristic, error: Error?) {
        if let error { note("Write failed: \(error.localizedDescription)") }
    }

    func peripheralIsReady(toSendWriteWithoutResponse p: CBPeripheral) { pumpOta() }
}
