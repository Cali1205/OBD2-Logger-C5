/* The one connection to the logger, owned by the app (not by a view), as Apple recommends for CoreBluetooth.
 * All delegate callbacks arrive on the main queue, so the observable state is only touched there. */
import CoreBluetooth
import CryptoKit
import Foundation
import Observation
#if canImport(UIKit)
import UIKit
#endif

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

@Observable
final class LoggerLink: NSObject {
    enum Phase: Equatable {
        case bluetoothOff, unauthorized, idle, scanning, connecting, pairing, ready
        case failed(String)
    }

    private(set) var phase: Phase = .idle
    private(set) var found: [FoundLogger] = []
    private(set) var hasCar2X = false      // the logger runs the Car2X build: the app shows its tab
    /// The logger to come back to: set once it is paired and ready, not when it is tapped.
    private(set) var knownDevice: UUID? = UserDefaults.standard.string(forKey: "logger.device").flatMap(UUID.init) {
        didSet { UserDefaults.standard.set(knownDevice?.uuidString, forKey: "logger.device") }
    }
    let session: LoggerSession             // what the logger told us
    let sniffer: Sniffer
    let car2x = Car2X()
    let dataLog = DataLog()
    let phoneUpload = PhoneUploader()

    @ObservationIgnored private var central: CBCentralManager!
    @ObservationIgnored private var peripheral: CBPeripheral?
    @ObservationIgnored private var rx: CBCharacteristic?
    @ObservationIgnored private var tx: CBCharacteristic?
    @ObservationIgnored private var otaChar: CBCharacteristic?
    @ObservationIgnored private var car2xChar: CBCharacteristic?
    @ObservationIgnored private var assembler = LineAssembler()
    @ObservationIgnored private var autoConnect = true     // off after "Disconnect" and after a pairing problem
    @ObservationIgnored private var wantsScan = false      // the connect screen is up, whether Bluetooth is or not

    @ObservationIgnored private var restored = false       // iOS started the app again for the logger, see willRestoreState

    @ObservationIgnored private var awake = false

    private static let pairingHelp = "Pairing failed. Forget the logger in iOS Settings › Bluetooth, unplug it and plug it in again, then connect and enter the PIN within 5 minutes."

    override init() {
        let sniffer = Sniffer()
        self.sniffer = sniffer
        session = LoggerSession(sniffer: sniffer)
        super.init()
        phoneUpload.onReply = { [weak self] line in self?.sendQuiet(line) }
        phoneUpload.onRelayChanged = { [weak self] in self.map { $0.send($0.phoneUpload.relayCommand()) } }
        central = CBCentralManager(delegate: self, queue: nil, options: [CBCentralManagerOptionRestoreIdentifierKey: "de.obd2logger.app.central"])
    }

    // MARK: actions

    func startScan() {
        wantsScan = true
        guard central.state == .poweredOn, phase != .connecting, phase != .pairing else { return }
        found.removeAll()
        phase = .scanning
        central.scanForPeripherals(withServices: [LoggerUUID.service], options: [CBCentralManagerScanOptionAllowDuplicatesKey: true])
    }

    func stopScan() {
        wantsScan = false
        central.stopScan()
        if phase == .scanning { phase = .idle }
    }

    func connect(_ id: UUID) {
        guard let p = central.retrievePeripherals(withIdentifiers: [id]).first else { startScan(); return }
        central.stopScan()
        if let old = peripheral, old.identifier != id { central.cancelPeripheralConnection(old); dropped() }
        autoConnect = true
        attach(p)
    }

    /// Gives up on a connection that is not ready yet, from the connect screen.
    func cancelConnect() {
        disconnect()
        peripheral = nil
    }

    func disconnect() {
        autoConnect = false
        if let p = peripheral { central.cancelPeripheralConnection(p) }
        dropped()
        phase = .idle       // a pending connect gets no callback
    }

    func forget() {
        cancelConnect()
        knownDevice = nil
        session.forget()
        hasCar2X = false; car2x.clear()
    }

    func send(_ command: String) {
        guard sendQuiet(command) else { return }
        session.note("→ " + (command.hasPrefix("set ") ? String(command.prefix { $0 != "=" }) + "=…" : command))   // values may be secrets
    }

    @discardableResult
    private func sendQuiet(_ command: String) -> Bool {
        guard let p = peripheral, let rx, phase == .ready else { return false }
        p.writeValue(Data((command + "\n").utf8), for: rx, type: .withResponse)
        return true
    }

    func refreshStatus() { send("status") }

    func searchWifi() {
        guard phase == .ready else { return }
        session.beginWifiSearch()
        send("wifi scan")
    }
    func uploadNow() { send("upload") }
    func reboot() { send("reboot") }

    /// Reads the stored fault codes; the car has to be on, nothing is cleared.
    func readFaults() {
        guard phase == .ready, !session.ota.busy else { return }
        let no = session.beginFaultScan()
        send("dtc")
        DispatchQueue.main.asyncAfter(deadline: .now() + 120) { [session] in session.faultScanTimedOut(no) }
    }

    /// The logger stops reading the car and passes on what another tester (OBDeleven …) says on the bus.
    func startSniffing() {
        guard phase == .ready else { return }
        session.startSniffing()
        send("sniff start")
    }

    func stopSniffing() {
        session.stopSniffing(connected: phase == .ready)
        send("sniff stop")
    }

    func loadConfig() {
        guard phase == .ready else { return }
        session.beginConfigLoad()
        send("config")
    }

    /// Sends only what changed, then saves on the card. The logger answers each line with ok/err.
    func apply(changes: [String: String]) {
        guard session.beginSave(connected: phase == .ready) else { return }
        for (key, value) in changes.sorted(by: { $0.key < $1.key }) { send("set \(key)=\(value)") }
        send("save")
    }

    func startUpdate(image: Data) {
        defer { keepAwake() }
        guard session.beginUpdate(image, connected: phase == .ready && otaChar != nil) else { return }
        let sha = SHA256.hash(data: image).map { String(format: "%02x", $0) }.joined()
        send("ota begin \(image.count) \(sha)")
    }

    func cancelUpdate() {
        session.cancelUpdate()
        send("ota cancel")
        keepAwake()
    }

    // MARK: internals

    private func attach(_ p: CBPeripheral) {
        peripheral = p
        p.delegate = self
        assembler.reset()
        phase = .connecting
        if restored && p.state == .connected { centralManager(central, didConnect: p) }      // iOS kept the connection for us
        else { central.connect(p, options: nil) }   // a pending connect never times out: it completes when the car is in range
        restored = false
    }

    /// The connection is gone, and with it everything that belonged to it.
    private func dropped() {
        rx = nil; tx = nil; otaChar = nil; car2xChar = nil
        assembler.reset()
        phoneUpload.disconnected()
        car2x.resetStream()
        session.disconnected()
        keepAwake()
    }

    /// The screen must not lock while an update is sent. Here, not in a view: any screen may be up.
    private func keepAwake() {
        #if canImport(UIKit)
        let busy = session.ota.busy
        guard busy != awake else { return }      // called for every line, hundreds a second while sniffing
        awake = busy
        MainActor.assumeIsolated { UIApplication.shared.isIdleTimerDisabled = busy }   // all callbacks are on the main queue
        #endif
    }

    private func isCurrent(_ p: CBPeripheral) -> Bool { p.identifier == peripheral?.identifier }

    /// Pairing problems need the user: the message stays and nothing is retried.
    private func fail(_ why: String, _ error: Error? = nil) {
        if Self.isPairing(error) {
            autoConnect = false
            phase = .failed(Self.pairingHelp)
        } else {
            phase = .failed(error?.localizedDescription ?? why)
        }
        if let p = peripheral { central.cancelPeripheralConnection(p) }
    }

    private static func isPairing(_ error: Error?) -> Bool {
        guard let e = error as NSError? else { return false }
        switch e.domain {
        case CBErrorDomain:
            return e.code == CBError.Code.peerRemovedPairingInformation.rawValue || e.code == CBError.Code.encryptionTimedOut.rawValue
        case CBATTErrorDomain:
            return e.code == CBATTError.Code.insufficientAuthentication.rawValue || e.code == CBATTError.Code.insufficientEncryption.rawValue
        default:
            return false
        }
    }

    private func retry(_ p: CBPeripheral) {
        DispatchQueue.main.asyncAfter(deadline: .now() + 2) { [weak self] in
            guard let self, self.autoConnect, self.isCurrent(p), self.central.state == .poweredOn, case .failed = self.phase else { return }
            self.attach(p)
        }
    }

    private func handle(_ line: String) {
        if UploadAssembler.handles(line) { phoneUpload.handle(line); return }   // too many for DataLog and the session log
        if line.hasPrefix("v2x own ") { car2x.own(String(line.dropFirst(8))); return }   // every 10 s while driving
        if !line.hasPrefix("c ") { dataLog.record(line) }     // sniffed frames have their own file
        for effect in session.apply(line) {
            switch effect {
            case .send(let command): send(command)
            case .pumpOta: pumpOta()
            }
        }
        if line.hasPrefix("hello "), phoneUpload.relayCommand() != "relay" { send(phoneUpload.relayCommand()) }
        keepAwake()
    }

    private func pumpOta() {
        guard let p = peripheral, let ch = otaChar else { return }
        let chunk = p.maximumWriteValueLength(for: .withoutResponse)
        while p.canSendWriteWithoutResponse, let piece = session.nextOtaPiece(maxChunk: chunk) {
            p.writeValue(piece, for: ch, type: .withoutResponse)
        }
    }
}

// MARK: - CBCentralManagerDelegate

extension LoggerLink: CBCentralManagerDelegate {
    func centralManagerDidUpdateState(_ c: CBCentralManager) {
        switch c.state {
        case .poweredOn:
            if autoConnect, let id = peripheral?.identifier ?? knownDevice { connect(id) }
            else {
                phase = .idle
                if wantsScan { startScan() }
            }
        case .unauthorized: dropped(); phase = .unauthorized
        default: dropped(); phase = .bluetoothOff       // no disconnect callback comes for this
        }
    }

    func centralManager(_ c: CBCentralManager, willRestoreState dict: [String: Any]) {
        guard let list = dict[CBCentralManagerRestoredStatePeripheralsKey] as? [CBPeripheral],
              let p = list.first(where: { $0.identifier == knownDevice }) ?? list.first else { return }
        peripheral = p
        p.delegate = self
        restored = true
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
        guard isCurrent(p) else { c.cancelPeripheralConnection(p); return }
        guard phase == .connecting else { return }      // restored: attach went on already, and then iOS reports it too
        phase = .pairing
        p.discoverServices([LoggerUUID.service, LoggerUUID.car2xService])
    }

    func centralManager(_ c: CBCentralManager, didFailToConnect p: CBPeripheral, error: Error?) {
        guard isCurrent(p) else { return }
        fail("Connection failed", error)
        if autoConnect { retry(p) }
    }

    func centralManager(_ c: CBCentralManager, didDisconnectPeripheral p: CBPeripheral, error: Error?) {
        guard isCurrent(p) else { return }
        dropped()
        if Self.isPairing(error) { fail("Disconnected", error) }
        guard autoConnect else {
            if case .failed = phase {} else { phase = .idle }
            return
        }
        guard c.state == .poweredOn else { return }
        // the logger sleeps when the car is off: wait for it to come back
        if case .failed = phase { retry(p) } else { attach(p) }
    }
}

// MARK: - CBPeripheralDelegate

extension LoggerLink: CBPeripheralDelegate {
    func peripheral(_ p: CBPeripheral, didDiscoverServices error: Error?) {
        guard isCurrent(p) else { return }
        guard let s = p.services?.first(where: { $0.uuid == LoggerUUID.service }) else {
            fail("No logger service found", error); return
        }
        if let v = p.services?.first(where: { $0.uuid == LoggerUUID.car2xService }) {
            p.discoverCharacteristics([LoggerUUID.car2xStream], for: v)
        } else {
            hasCar2X = false
        }
        p.discoverCharacteristics([LoggerUUID.rx, LoggerUUID.tx, LoggerUUID.ota], for: s)
    }

    func peripheral(_ p: CBPeripheral, didDiscoverCharacteristicsFor s: CBService, error: Error?) {
        guard isCurrent(p) else { return }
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
        guard let tx else { fail("Logger firmware is too old", error); return }
        if tx.isNotifying {
            becomeReady(p)      // restored link is already paired and notifying
            return
        }
        // The read is protected: on first contact iOS pairs here and asks for the PIN.
        p.readValue(for: tx)
    }

    private func becomeReady(_ p: CBPeripheral) {
        phase = .ready
        knownDevice = p.identifier
        if let car2xChar { p.setNotifyValue(true, for: car2xChar) }   // paired now: the logger sends frames only then
        send("hello")
    }

    func peripheral(_ p: CBPeripheral, didUpdateValueFor ch: CBCharacteristic, error: Error?) {
        guard isCurrent(p) else { return }
        if ch.uuid == LoggerUUID.car2xStream { car2x.feed(ch.value ?? Data()); return }
        guard ch.uuid == LoggerUUID.tx else { return }
        if let error { fail("Reading failed", error); return }
        if !ch.isNotifying {
            p.setNotifyValue(true, for: ch)      // the answer to our read: paired, now subscribe
            return
        }
        for line in assembler.feed(ch.value ?? Data()) { handle(line) }
    }

    func peripheral(_ p: CBPeripheral, didUpdateNotificationStateFor ch: CBCharacteristic, error: Error?) {
        guard isCurrent(p), ch.uuid == LoggerUUID.tx else { return }
        if let error { fail("Subscribing failed", error); return }
        if ch.isNotifying {
            becomeReady(p)
        }
    }

    func peripheral(_ p: CBPeripheral, didWriteValueFor ch: CBCharacteristic, error: Error?) {
        guard isCurrent(p), let error else { return }
        session.note("Write failed: \(error.localizedDescription)")
        if Self.isPairing(error) { fail("Write failed", error) }
    }

    func peripheralIsReady(toSendWriteWithoutResponse p: CBPeripheral) {
        if isCurrent(p) { pumpOta() }
    }
}
