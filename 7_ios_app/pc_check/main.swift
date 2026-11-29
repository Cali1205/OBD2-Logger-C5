/* The app's protocol layer, run on any machine with Swift (also Windows/Linux):
 *   swiftc ../OBD2Logger/Model/LoggerProtocol.swift ../OBD2Logger/Model/Signals.swift main.swift -o pc_check && ./pc_check */
import Foundation

var failures = 0, checks = 0
func check(_ ok: Bool, _ what: String) {
    checks += 1
    if !ok { failures += 1; print("FAIL: \(what)") }
}

// a message cut into notification-sized pieces, with two messages in one piece
var asm = LineAssembler()
let text = "hello 1.2.0 OBD2-Logger\nlive 5321000 soc_pct=73.4,power_kw=-4.905,duration_s=12i\nok set inter"
let bytes = Data(text.utf8)
var lines: [String] = []
for start in stride(from: 0, to: bytes.count, by: 20) { lines += asm.feed(bytes.subdata(in: start..<min(start + 20, bytes.count))) }
check(lines.count == 2, "two complete lines, the third waits: \(lines)")
lines += asm.feed(Data("val_s\r\n".utf8))
check(lines.last == "ok set interval_s", "CR is cut: \(lines.last ?? "")")
check(asm.feed(Data("ä".utf8)).isEmpty && asm.feed(Data("\n".utf8)) == ["ä"], "UTF-8 across pieces")

switch LoggerMessage.parse(lines[1]) {
case .live(let r):
    check(r.deviceMs == 5321000 && r["soc_pct"] == 73.4 && r["power_kw"] == -4.905 && r["duration_s"] == 12, "live fields")
    check(r.fields.map(\.name) == ["soc_pct", "power_kw", "duration_s"], "order kept")
default: check(false, "live parsed")
}
check(LoggerMessage.parse("hello 1.2.0 Mein Logger") == .hello(firmware: "1.2.0", name: "Mein Logger"), "name with a space")

let st = #"status {"state":"active","vbat":14.21,"pending":true,"wifi":"Zu \"Hause\"","upload_s":-1,"uptime_s":5321,"rounds":118,"fw":"1.2.0","heap":81234,"pairing":false,"vehicle":"idbuzz","card":false}"#
if case .status(let s) = LoggerMessage.parse(st) {
    check(s.state == "active" && s.wifi == "Zu \"Hause\"" && s.upload_s == -1 && s.pending && s.card == false, "status JSON")
} else { check(false, "status parsed") }

let meta = LoggerMessage.parse("meta v_awake real 6 16 0")
check(meta == .meta(ConfigMeta(key: "v_awake", type: .real, min: 6, max: 16, secret: false)), "meta")
check(LoggerMessage.parse("cfg wifi1_pass=a=b") == .cfg(key: "wifi1_pass", value: "a=b"), "cfg value keeps '='")
check(LoggerMessage.parse("cfg-end unsaved") == .cfgEnd(saved: false) && LoggerMessage.parse("cfg-end saved") == .cfgEnd(saved: true), "cfg-end")
check(LoggerMessage.parse("ota at 40960") == .otaAt(40960), "ota progress")
check(LoggerMessage.parse("err set interval_s value not allowed") == .err("set interval_s value not allowed"), "err")
check(LoggerMessage.parse("status {broken") == .unknown("status {broken"), "broken JSON is unknown, not a crash")

// validation mirrors core.c cfg_set
let iv = ConfigMeta(key: "interval_s", type: .int, min: 1, max: 3600, secret: false)
check(iv.problem(with: "5") == nil && iv.problem(with: "0") != nil && iv.problem(with: "5.5") != nil && iv.problem(with: "") != nil, "int range")
check(ConfigMeta(key: "can_pad", type: .int, min: 0, max: 255, secret: false).problem(with: "0x55") == nil, "hex")
let va = ConfigMeta(key: "v_awake", type: .real, min: 6, max: 16, secret: false)
check(va.problem(with: "13,2") == nil && va.problem(with: "17") != nil, "real with German comma")
let nm = ConfigMeta(key: "ble_name", type: .str, min: 1, max: 29, secret: false)
check(nm.problem(with: "") != nil && nm.problem(with: String(repeating: "x", count: 30)) != nil && nm.problem(with: "Bus") == nil, "string bounds")

// OTA pacing: window respected, everything sent exactly once
let image = Data((0..<20000).map { UInt8($0 & 0xFF) })
var pacer = OtaPacer(image: image, window: 8192)
var out = Data()
while let c = pacer.next(maxChunk: 180) { out.append(c) }
check(pacer.sent == 8192, "stops at the window: \(pacer.sent)")
pacer.acknowledge(4096)
while let c = pacer.next(maxChunk: 180) { out.append(c) }
check(pacer.sent == 4096 + 8192, "window slides with the acknowledgement")
pacer.acknowledge(20000)
while let c = pacer.next(maxChunk: 180) { out.append(c) }
check(out == image && pacer.done && pacer.progress == 1, "image arrives whole and in order")

check(Signals.info("soc_pct").unit == "%" && Signals.info("gps_lat").decimals == 6 && Signals.info("nope").title == "nope", "signal catalog")

print("\(checks) checks, \(failures) failed")
exit(failures == 0 ? 0 : 1)
