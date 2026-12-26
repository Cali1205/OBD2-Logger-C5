/* Just enough of CoreBluetooth and CryptoKit, with Apple's signatures, to type-check LoggerLink.swift on
 * a machine without the iOS SDK (see typecheck.sh). Nothing here runs. */
import Foundation

class CBUUID: Equatable {
    init(string: String) { s = string }
    let s: String
    static func == (a: CBUUID, b: CBUUID) -> Bool { a.s == b.s }
}

enum CBManagerState: Int { case unknown, resetting, unsupported, unauthorized, poweredOff, poweredOn }
enum CBPeripheralState: Int { case disconnected, connecting, connected, disconnecting }
enum CBCharacteristicWriteType: Int { case withResponse, withoutResponse }

let CBAdvertisementDataLocalNameKey = "kCBAdvDataLocalName"
let CBCentralManagerScanOptionAllowDuplicatesKey = "kCBScanOptionAllowDuplicates"
let CBCentralManagerOptionRestoreIdentifierKey = "kCBInitOptionRestoreIdentifier"
let CBCentralManagerRestoredStatePeripheralsKey = "kCBRestoredPeripherals"
let CBATTErrorDomain = "CBATTErrorDomain"
let CBErrorDomain = "CBErrorDomain"

struct CBError {
    enum Code: Int { case peerRemovedPairingInformation = 14, encryptionTimedOut = 15 }
}

struct CBATTError {
    enum Code: Int { case insufficientAuthentication = 5, insufficientEncryption = 15 }
}

class CBAttribute: NSObject { var uuid = CBUUID(string: "") }
class CBService: CBAttribute { var characteristics: [CBCharacteristic]? }
class CBCharacteristic: CBAttribute { var value: Data?; var isNotifying = false }

protocol CBPeripheralDelegate: AnyObject {}
class CBPeripheral: NSObject {
    var identifier = UUID()
    var name: String?
    var state = CBPeripheralState.disconnected
    var services: [CBService]?
    weak var delegate: CBPeripheralDelegate?
    var canSendWriteWithoutResponse = true
    func discoverServices(_ s: [CBUUID]?) {}
    func discoverCharacteristics(_ c: [CBUUID]?, for s: CBService) {}
    func readValue(for c: CBCharacteristic) {}
    func setNotifyValue(_ on: Bool, for c: CBCharacteristic) {}
    func writeValue(_ d: Data, for c: CBCharacteristic, type: CBCharacteristicWriteType) {}
    func maximumWriteValueLength(for t: CBCharacteristicWriteType) -> Int { 180 }
}

protocol CBCentralManagerDelegate: AnyObject {}
class CBCentralManager: NSObject {
    init(delegate: CBCentralManagerDelegate?, queue: DispatchQueue?, options: [String: Any]? = nil) {}
    var state = CBManagerState.unknown
    func scanForPeripherals(withServices s: [CBUUID]?, options: [String: Any]? = nil) {}
    func stopScan() {}
    func retrievePeripherals(withIdentifiers ids: [UUID]) -> [CBPeripheral] { [] }
    func connect(_ p: CBPeripheral, options: [String: Any]? = nil) {}
    func cancelPeripheralConnection(_ p: CBPeripheral) {}
}

enum SHA256 {
    static func hash(data: Data) -> [UInt8] { [] }
}

enum Keychain {
    static var kept: [String: String] = [:]
    static var refuses = false
    static func get(_ account: String) -> String? { kept[account] }
    @discardableResult static func set(_ value: String, for account: String) -> Bool {
        if !refuses { kept[account] = value }
        return !refuses
    }
    static func remove(_ account: String) { kept[account] = nil }
}
