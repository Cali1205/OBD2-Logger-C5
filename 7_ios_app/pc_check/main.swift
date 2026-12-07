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
check(LoggerMessage.parse("hello 1.2.0 My Logger") == .hello(firmware: "1.2.0", name: "My Logger"), "name with a space")

let st = #"status {"state":"active","vbat":14.21,"pending":true,"wifi":"At \"Home\"","upload_s":-1,"uptime_s":5321,"rounds":118,"fw":"1.2.0","heap":81234,"pairing":false,"vehicle":"idbuzz","card":false,"trip_s":125,"charge_s":-1,"wifi_err":"Home: password wrong?","store":"flash"}"#
if case .status(let s) = LoggerMessage.parse(st) {
    check(s.state == "active" && s.wifi == "At \"Home\"" && s.upload_s == -1 && s.pending && s.card == false && s.trip_s == 125 && s.charge_s == -1 && s.wifi_err == "Home: password wrong?" && s.store == "flash", "status JSON")
} else { check(false, "status parsed") }

let meta = LoggerMessage.parse("meta v_awake real 6 16 0")
check(meta == .meta(ConfigMeta(key: "v_awake", type: .real, min: 6, max: 16, secret: false)), "meta")
check(LoggerMessage.parse("cfg wifi1_pass=a=b") == .cfg(key: "wifi1_pass", value: "a=b"), "cfg value keeps '='")
check(LoggerMessage.parse("cfg-end unsaved") == .cfgEnd(saved: false) && LoggerMessage.parse("cfg-end saved") == .cfgEnd(saved: true), "cfg-end")
check(LoggerMessage.parse("ota at 40960") == .otaAt(40960), "ota progress")
check(LoggerMessage.parse("err set interval_s value not allowed") == .err("set interval_s value not allowed"), "err")
check(LoggerMessage.parse("wifi -61 149 wpa2/3 Rainer’s iPhone") == .wifi(WifiNetwork(ssid: "Rainer’s iPhone", rssi: -61, channel: 149, security: "wpa2/3")), "wifi line, name with spaces")
check(LoggerMessage.parse("wifi-end 7") == .wifiEnd && LoggerMessage.parse("wifi x") == .unknown("wifi x"), "wifi-end, broken wifi line")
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

// sniffer decoder: the same capture as 3_firmware/test/host/sniff_test.cjs checks the panel's JavaScript with
let capture = """
(10.000000) note #clock 2026-11-25T10:00:00.000Z
(10.100000) can0 17FC0076#0322F19055555555
(10.110000) can0 17FE0076#101462F190575630
(10.111000) can0 17FC0076#300000AAAAAAAAAA
(10.112000) can0 17FE0076#215A5A5A31323334
(10.113000) can0 17FE0076#2235363738393031
(10.200000) note tippe jetzt Codierung
(10.300000) can0 710#0322F1875555555
(10.300000) can0 710#0322F18755555555
(10.301000) can0 746#0322028C55555555
(10.310000) can0 7B0#037F223155555555
(10.320000) can0 77A#0662F18731323355
(10.400000) can0 17FC0076#062E06000102035555
(10.400000) can0 17FC0076#062E060001020355
(10.410000) can0 17FE0076#037F2E7855555555
(11.410000) can0 17FE0076#036E060055555555
(12.000000) can0 710#0322F18755555555
(12.010000) can0 77A#0662F18731323455
(12.100000) can0 17FC0076#023E005555555555
(12.110000) can0 17FE0076#027E005555555555
"""
var dec = SniffDecoder()
for l in capture.split(whereSeparator: \.isNewline) { dec.line(String(l)) }
let hexs = { (a: [UInt8]?) in (a ?? []).map { String(format: "%02x", $0) }.joined() }
check(dec.clock?.date == UDS.isoDate("2026-11-25T10:00:00Z"), "#clock note sets the wall clock")
check(dec.rows.filter { $0.kind == .note }.map(\.text) == ["tippe jetzt Codierung"], "#clock is not a visible note")
let txs = dec.rows.filter { $0.kind == .tx }
check(txs.count == 6, "malformed frames ignored, one row per request: \(txs.map(\.text))")
if txs.count == 6 {
    let (vin, gw1, clim, wr, gw2, tp) = (txs[0], txs[1], txs[2], txs[3], txs[4], txs[5])
    check(vin.text == "ReadDID F190" && UDS.ascii(vin.shownAnswer ?? []) == "WV0ZZZ12345678901" && vin.rid == 0x17FE0076, "multi-frame answer reassembled across the flow control frame")
    check(hexs(clim.a) == "7f2231", "answer from 7B0 goes to the request on 746 although 710 was asked earlier")
    check(hexs(gw1.a) == "62f187313233" && dec.pair[0x77A] == 0x710, "11-bit pair 710/77A learnt without a rule")
    check(wr.write && hexs(wr.a) == "6e0600" && wr.latencyMs == 1010, "write flagged, response pending waited out")
    check(hexs(gw2.a) == "62f187313234" && tp.text == "TesterPresent 00", "second read, tester present")
}
check(dec.dids["\(0x710):\(0xF187)"]?.changes == 1 && dec.dids["\(0x710):\(0xF187)"]?.reads == 2, "value change counted")
check(dec.dids["\(0x17FC0076):\(0x0600)"]?.written == true && hexs(dec.dids["\(0x17FC0076):\(0x0600)"]?.val) == "010203", "write lands in the DID table")
let lf = SniffFrame.parse(logger: "c 12.000345 17FC0076#0322F19055555555")
check(lf == SniffFrame(t: 12.000345, id: 0x17FC0076, ext: true, data: [3, 0x22, 0xF1, 0x90, 0x55, 0x55, 0x55, 0x55]), "logger stream line")
check(lf?.candump == "(12.000345) can0 17FC0076#0322F19055555555", "candump line for the file")
check(SniffFrame.parse(logger: "c 1.0 7E8#0") == nil && SniffFrame.parse(logger: "c 1.0 7E8#001122334455667788") == nil, "bad frames refused")
check(LoggerMessage.parse("sniff lost 12") == .sniffLost(12) && LoggerMessage.parse("sniff off car asleep") == .sniffOff("car asleep"), "sniff lines")

// a session: frames and a note to the file, and the file read back as the recordings list opens it
let folderExisted = FileManager.default.fileExists(atPath: Sniffer.folder.path)
let live = Sniffer()
live.begin()
for l in ["c 1.000000 17FC0076#0322F19055555555", "c 1.010000 17FE0076#101462F190575630", "c 1.011000 17FC0076#300000AAAAAAAAAA",
          "c 1.012000 17FE0076#215A5A5A31323334", "c 1.013000 17FE0076#2235363738393031"] { live.ingest(l) }
live.note("now\ncoding")
live.end(reason: nil)
check(live.frames == 5 && live.state == .off && live.decoder.rows.count == 2, "live session: \(live.frames) frames, \(live.decoder.rows.count) rows")
if let file = live.recording {
    let back = Sniffer()
    back.open(file)
    check(back.frames == 5 && back.decoder.rows.first?.text == "ReadDID F190" && back.decoder.rows.last?.text == "now coding"
          && back.decoder.clock != nil && UDS.ascii(back.decoder.rows.first?.shownAnswer ?? []) == "WV0ZZZ12345678901", "recording read back")
    try? FileManager.default.removeItem(at: file)
    if !folderExisted { try? FileManager.default.removeItem(at: Sniffer.folder) }
} else { check(false, "recording file") }

// why values are missing
check(LoggerMessage.parse("miss 5000 outside_temp_c=none-dropped,vin=refused") == .miss(["outside_temp_c": "none-dropped", "vin": "refused"]), "miss line")

// a trip seen as it ended, then replayed from the logger's memory: one trip, ended at the same time
let ended = Date(timeIntervalSince1970: 1_000_000)
let tripLive = Summary(line: "trip 120000 duration_s=600i,distance_km=12.5", now: ended)
let tripReplay = Summary(line: "trip 120000 duration_s=600i,distance_km=12.5,ago_s=4200", now: ended.addingTimeInterval(3600))
check(tripLive != nil && tripReplay != nil && tripLive!.same(as: tripReplay!), "replay is the same trip")
check(tripReplay?.received == ended && tripReplay?.reading["ago_s"] == nil, "replay dated by ago_s: \(String(describing: tripReplay?.received))")
check(Summary(line: "live 1 a=1", now: ended) == nil, "only trips and charges")

// the day's file and the kept trips, in a scratch folder
let scratch = FileManager.default.temporaryDirectory.appendingPathComponent("obd2logger_datalog_\(UUID().uuidString)")
let log = DataLog(folder: scratch, now: ended)
log.record("live 1 soc_pct=50", at: ended)
log.record("cfg wifi1_pass=secret", at: ended)
let day = (try? String(contentsOf: log.files.first ?? scratch, encoding: .utf8)) ?? ""
check(log.files.count == 1 && day.contains("live 1 soc_pct=50") && !day.contains("secret"), "day file without settings: \(day)")
_ = DataLog(folder: scratch, now: ended.addingTimeInterval(Double(DataLog.keepDays + 1) * 86400))
check(!FileManager.default.fileExists(atPath: log.files.first?.path ?? scratch.appendingPathComponent("x").path), "old days removed")
let kept = scratch.appendingPathComponent("summaries.txt")
DataLog.keep("trip 120000 duration_s=600i,distance_km=12.5,ago_s=4200", arrived: ended.addingTimeInterval(3600), in: kept)
DataLog.keep("charge 9000 duration_s=60i,energy_kwh=3", arrived: ended.addingTimeInterval(7200), in: kept)
let back = DataLog.loadSummaries(from: kept)
check(back.count == 2 && back[0].kind == .charge && back[1].received == ended, "kept summaries read back")
try? FileManager.default.removeItem(at: scratch)

print("\(checks) checks, \(failures) failed")
exit(failures == 0 ? 0 : 1)
