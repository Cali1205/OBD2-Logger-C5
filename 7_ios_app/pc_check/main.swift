/* The app's protocol layer, run on any machine with Swift (also Windows/Linux):
 *   sh typecheck.sh */
import Foundation
#if canImport(FoundationNetworking)
import FoundationNetworking
#endif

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
check(LoggerMessage.parse("wifi -61 149 wpa2/3 Anna’s iPhone") == .wifi(WifiNetwork(ssid: "Anna’s iPhone", rssi: -61, channel: 149, security: "wpa2/3")), "wifi line, name with spaces")
check(LoggerMessage.parse("wifi-end 7") == .wifiEnd && LoggerMessage.parse("wifi x") == .unknown("wifi x"), "wifi-end, broken wifi line")
check(LoggerMessage.parse("status {broken") == .unknown("status {broken"), "broken JSON is unknown, not a crash")

// validation mirrors cfg.c cfg_set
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
check(out == image && pacer.done, "image arrives whole and in order")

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
check(live.transcriptExport()().contains("ReadDID F190") && live.transcriptExport()().contains("### "), "transcript")
if let file = live.recording, let back = Sniffer.read(file) {
    check(back.frames == 5 && back.decoder.rows.first?.text == "ReadDID F190" && back.decoder.rows.last?.text == "now coding"
          && back.decoder.clock != nil && UDS.ascii(back.decoder.rows.first?.shownAnswer ?? []) == "WV0ZZZ12345678901", "recording read back")
    try? FileManager.default.removeItem(at: file)
    if !folderExisted { try? FileManager.default.removeItem(at: Sniffer.folder) }
} else { check(false, "recording file") }

// why values are missing
check(LoggerMessage.parse("miss 5000 outside_temp_c=none-dropped,vin=refused")
      == .miss(["outside_temp_c": MissReason(cause: .noAnswer, dropped: true), "vin": MissReason(cause: .refused)]), "miss line")
check(MissReason("txfail-dropped") == MissReason(cause: .txfail, dropped: true) && MissReason("x") == nil, "miss reasons")

// a trip seen as it ended, then replayed from the logger's memory: one trip, ended at the same time
let ended = Date(timeIntervalSince1970: 1_000_000)
let tripLive = Summary(line: "trip 120000 duration_s=600i,distance_km=12.5", now: ended)
let tripReplay = Summary(line: "trip 120000 duration_s=600i,distance_km=12.5,ago_s=4200", now: ended.addingTimeInterval(3600))
check(tripLive != nil && tripReplay != nil && tripLive!.same(as: tripReplay!), "replay is the same trip")
check(tripReplay?.ended == ended && tripReplay?.reading["ago_s"] == nil, "replay dated by ago_s: \(String(describing: tripReplay?.ended))")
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
check(back.count == 2 && back[0].kind == .trip && back[0].ended == ended && Summary.newestFirst(back)[0].kind == .charge, "kept summaries read back")
try? FileManager.default.removeItem(at: scratch)

// Car2X: a real CAM (3_firmware/test/host/v2x_frames.h F0, position moved to Berlin) in the logger's stream
// format, cut into notification-sized pieces; values as the firmware's C decoder reads them
let camHex = "88000000ffffffffffffce4e70366066ffffffffffff100f2300aaaa0300000089471200050103810040038081ae20500280008a01001400ce4e703660664f3180181f4d5d9d07f941ee81b20a7c0000a00007d100000202703660668018405a9e48d3ae68627dc23422c73248a31058a7c0e0d99602a88a3733e321fe2e203f1f9459810256002e81ba18ce0033f004741756c80001f3802060bd7633800ddc012105cd32000068e00c482d418ce0031f00ca416b8c670018b808960b4f633800d3c041d0589b19c0068e01cb82d798ce0034700b8416e0c67001a240012400029175595d28a580b0f5cd4e7036606680828ba2e0140f0d0a7f09020fe7a156531fbc1db0caf4a4c6732a3bd19b71a25f70d57e41dcd5e6aea727e105dff67cb537e753626cc05ef822d8400ce353bf3082000065000000344b"
let cam = stride(from: 0, to: camHex.count, by: 2).map { i -> UInt8 in
    let a = camHex.index(camHex.startIndex, offsetBy: i); return UInt8(camHex[a...camHex.index(after: a)], radix: 16)! }
var record = Data("ITS5".utf8) + Data([1, 0, 0, 0, 0, 0, 0, 0, UInt8(cam.count & 0xFF), UInt8(cam.count >> 8)]) + Data(cam)
record = Data([0x00, 0x49]) + record + record          // noise before it, then the frame twice
let c2x = Car2X()
for start in stride(from: 0, to: record.count, by: 20) { c2x.feed(record.subdata(in: start..<min(start + 20, record.count))) }
let heard = c2x.stations.values.first
check(c2x.frames == 2 && c2x.stations.count == 1 && heard?.count == 2, "two frames, one sender: \(c2x.frames) \(c2x.stations.count)")
check(abs((heard?.latitude ?? 0) - 52.5163933) < 1e-7 && abs((heard?.longitude ?? 0) - 13.3775854) < 1e-7, "position \(String(describing: heard?.latitude))")
check(abs((heard?.speedMps ?? 0) * 3.6 - 15.62) < 0.01 && abs((heard?.headingDeg ?? 0) - 268.4) < 0.01, "speed and heading")
check(heard?.msgType == .cam && heard?.secured == true && heard?.cam?.stationType == 5, "signed CAM of a car")
check(heard?.cam?.lights?.rawValue == 129 && heard?.cam?.control == [.brakePedal] && heard?.braking == true, "lights 129, brake pedal")
check(abs((heard?.cam?.longAccel ?? 0) + 1.9) < 1e-9 && abs((heard?.cam?.yawRateDegPerSec ?? 0) + 1.15) < 1e-9, "acceleration and yaw rate")
check(heard?.mac == "ce:4e:70:36:60:66" && c2x.isOwn(heard!) == false, "sender \(heard?.mac ?? "")")
c2x.own("CE:4E:70:36:60:66")
check(c2x.isOwn(heard!) && c2x.visible.count == 1, "the logger names the own car")
c2x.own("11:22:33:44:55:66")
check(c2x.visible.isEmpty, "the own car's old pseudonym leaves the map")
c2x.own("CE:4E:70:36:60:66")
check(c2x.visible.count == 1, "and is back when the car uses it again")
c2x.clear()
check(c2x.frames == 0 && c2x.stations.isEmpty && c2x.ownMac == nil, "clear resets stations and own car")

// the session: all message handling, without Bluetooth
let dir = FileManager.default.temporaryDirectory.appendingPathComponent("obd2logger_session_\(UUID().uuidString)")
let sums = dir.appendingPathComponent("summaries.txt"), snap = dir.appendingPathComponent("signals.json")
let t0 = Date(timeIntervalSince1970: 1_800_000_000)
func at(_ seconds: Double) -> Date { t0.addingTimeInterval(seconds) }
func status(_ state: String, uptime: Int) -> String {
    #"status {"state":"\#(state)","vbat":13.1,"pending":false,"wifi":"","upload_s":-1,"uptime_s":\#(uptime),"rounds":1,"fw":"1.2.0","heap":1,"pairing":false,"vehicle":"x"}"#
}
let sniffFolderExisted = FileManager.default.fileExists(atPath: Sniffer.folder.path)
let sn = Sniffer()
let session = LoggerSession(sniffer: sn, summaryFile: sums, snapshotFile: snap)
@discardableResult func feed(_ line: String, _ seconds: Double = 0) -> [LoggerSession.Effect] { session.apply(line, now: at(seconds)) }

check(feed("hello 1.2.0 My Logger") == [.send("time 1800000000000")] && session.firmware == "1.2.0" && session.deviceName == "My Logger", "hello asks for the time")
check(LoggerState("usb") == .usb && LoggerState("new") == .unknown("new"), "logger states")

// the replayed last round is as old as the status before it says, and is not added twice
feed(status("active", uptime: 1000))
feed("live 400000 soc_pct=50,power_kw=-3")
check(session.signals.date(of: "soc_pct") == at(-600) && session.signals.isStale("soc_pct", now: t0), "replayed round dated by its age")
feed(status("active", uptime: 1000), 3)
feed("live 400000 soc_pct=50,power_kw=-3", 3)
check(session.signals.history("soc_pct", now: at(3)).count == 1 && session.signals.date(of: "soc_pct") == at(-600), "same round not added twice")
feed("live 1005000 soc_pct=51", 5)
check(session.signals.date(of: "soc_pct") == at(5) && session.signals["soc_pct"] == 51 && session.signals["power_kw"] == -3, "a fresh round is now")
feed("miss 1 vin=refused")
check(session.missing["vin"]?.cause == .refused, "missing value noted")
feed("live 1010000 vin=1", 10)
check(session.missing["vin"] == nil, "and cleared when it comes")

// disconnect in the middle of the settings, then a clean load
session.beginConfigLoad()
feed("meta interval_s int 1 3600 0"); feed("cfg interval_s=5")
session.disconnected(now: at(11))
check(!session.configLoading && session.config.isEmpty, "settings load ends with the connection")
session.beginConfigLoad()
feed("meta interval_s int 1 3600 0"); feed("cfg interval_s=5"); feed("cfg-end unsaved")
check(session.config.count == 1 && session.configUnsaved && !session.configLoading, "settings loaded once")

session.beginWifiSearch()
feed("wifi -70 1 wpa2 Home"); feed("wifi -50 36 wpa2 Home"); feed("wifi -60 6 open Cafe")
check(session.searchingWifi && session.networks.map(\.ssid) == ["Home", "Cafe"] && session.networks[0].rssi == -50, "networks merged, strongest first")
session.disconnected(now: at(12))
check(!session.searchingWifi, "search ends with the connection")
session.beginWifiSearch()
feed("err unknown command")
check(!session.searchingWifi && session.replies.isEmpty, "firmware without the search")

// saving
check(session.beginSave(connected: true), "save starts")
feed("ok set interval_s")
feed("err set ble_pin value not allowed")
session.disconnected(now: at(13))
check(session.replies == [ConfigReply(key: "interval_s", ok: true), ConfigReply(key: "ble_pin", ok: false, reason: "value not allowed"),
                          ConfigReply(key: nil, ok: false, reason: "connection lost")], "lost save is a visible failure: \(session.replies)")
check(session.beginSave(connected: true), "save again")
feed("err time")
feed("ok save restart to apply")
session.disconnected(now: at(14))
check(session.replies == [ConfigReply(key: nil, ok: true, reason: "restart to apply")] && !session.configUnsaved, "answered save stays as it was")
check(!session.beginSave(connected: false) && session.replies.first?.ok == false, "save without a connection fails at once")

// firmware update
var bin = Data(count: 20000); bin[0] = 0xE9
check(FirmwareImage.isValid(bin) && !FirmwareImage.isValid(Data(count: 20000)) && !FirmwareImage.isValid(Data([0xE9])), "firmware image")
check(!session.beginUpdate(bin, connected: false) && session.ota == .failed("Not connected to the logger"), "update needs a connection")
check(session.beginUpdate(bin, connected: true) && session.ota == .preparing && session.ota.busy, "preparing")
check(feed("ok ota ready 8192") == [.pumpOta] && session.ota == .sending(done: 0, total: 20000), "ready")
var written = 0
while let piece = session.nextOtaPiece(maxChunk: 180) { written += piece.count }
check(written == 8192, "one window: \(written)")
feed("ota at 4096")
check(session.ota == .sending(done: 4096, total: 20000) && session.ota.progress == 4096.0 / 20000, "sending")
feed("ota at 20000")
check(session.ota == .verifying && session.ota.busy && session.ota.progress == 1, "all acknowledged is not installed yet")
feed("ok ota done 1.3.0")
check(session.ota == .installed(version: "1.3.0") && !session.ota.busy, "installed")
session.disconnected(now: at(15))
check(session.ota == .installed(version: "1.3.0"), "installed survives the restart's disconnect")
feed("hello 1.3.0 My Logger")
check(session.ota == .idle, "and ends with the next hello")
_ = session.beginUpdate(bin, connected: true)
feed("ok ota ready 8192")
session.disconnected(now: at(16))
check(session.ota == .failed("Connection lost during the update") && session.nextOtaPiece(maxChunk: 180) == nil, "update lost with the connection")
_ = session.beginUpdate(bin, connected: true)
session.cancelUpdate()
feed("ok ota ready 8192"); feed("ok ota cancel"); feed("err ota cancelled"); feed("err ota timeout, no data for 15 s")
check(session.ota == .cancelled && session.replies.count == 1, "cancel ends as cancelled: \(session.ota)")
_ = session.beginUpdate(bin, connected: true)
feed("err ota cancelled")                       // the abandoned one speaking late
check(session.ota == .preparing, "late cancel leaves the new update alone")
feed("err ota checksum does not match")
check(session.ota == .failed("checksum does not match"), "update error")

// stop listening while out of reach: the logger still listens, and must be told
session.startSniffing()
feed(status("sniff", uptime: 2000))
check(sn.state == .listening, "listening")
let first = sn.recording
session.stopSniffing(connected: false)
check(sn.state == .off, "stopped here")
feed("c 1.000000 17FC0076#0322F19055555555")
check(sn.state == .off, "frames do not restart it")
check(feed(status("sniff", uptime: 2001)) == [.send("sniff stop")] && sn.state == .off, "stop sent on reconnect")
feed(status("active", uptime: 2002))
check(feed(status("sniff", uptime: 2003)).isEmpty && sn.state == .listening, "a later session is taken up again")
session.disconnected(now: at(17))
check(sn.state == .listening, "the logger keeps listening through a lost connection")
let second = sn.recording
sn.end(reason: nil)                             // closes the file, so that it can go
for f in [first, second].compactMap({ $0 }) { try? FileManager.default.removeItem(at: f) }
if !sniffFolderExisted { try? FileManager.default.removeItem(at: Sniffer.folder) }

// trips and charges: when they were
feed("hello 1.3.0 My Logger", 100)
feed("trip 100 duration_s=600i,distance_km=10,energy_kwh=2", 102)        // replayed: nobody knows when
feed("trip 200 duration_s=300i,distance_km=1", 103)
feed("charge 300 duration_s=60i,energy_kwh=5,dc=1i", 200)                 // just ended
feed("trip 400 duration_s=100i,ago_s=1000", 104)
check(session.summaries.map(\.reading.deviceMs) == [300, 400, 200, 100], "dated newest first, undated by the logger's order: \(session.summaries.map(\.reading.deviceMs))")
check(session.summaries[0].ended == at(200) && session.summaries[1].started == at(-896) && session.summaries[3].ended == nil, "dates")
feed("trip 100 duration_s=600i,distance_km=10,energy_kwh=2,start_utc_s=1799000000i", 300)
let dated = session.summaries.first { $0.reading.deviceMs == 100 }
check(session.summaries.count == 4 && dated?.started == Date(timeIntervalSince1970: 1_799_000_000) && dated?.reading["start_utc_s"] == nil, "a later replay dates it")
let reread = Summary.newestFirst(DataLog.loadSummaries(from: sums))
check(reread.count == 4 && reread.map(\.ended) == session.summaries.map(\.ended), "and the file is rewritten")
try? Data("1000000.0 trip 1 duration_s=60i\n".utf8).write(to: dir.appendingPathComponent("old.txt"))
check(DataLog.loadSummaries(from: dir.appendingPathComponent("old.txt")).first?.ended == Date(timeIntervalSince1970: 1_000_000), "old file format")

// what the car showed last survives the app
session.disconnected(now: at(400))
let later = LoggerSession(sniffer: sn, summaryFile: sums, snapshotFile: snap)
check(later.signals["soc_pct"] == 51 && later.signals.date(of: "soc_pct") == at(5) && later.signals.latestAt == at(10)
      && later.signals.history("soc_pct", now: at(400)).isEmpty && later.summaries.count == 4, "snapshot read back")
later.forget()
check(later.signals.isEmpty && later.summaries.count == 4 && !FileManager.default.fileExists(atPath: snap.path), "forget keeps the trips only")
try? FileManager.default.removeItem(at: dir)

// signal history
var store = SignalStore()
for (sec, v) in [(0.0, 1.0), (5, 2), (100, 3)] { store.add(Reading(deviceMs: Int64(sec), fields: [("a", v)]), at: at(sec)) }
check(store.history("a", now: at(100)).map(\.segment) == [0, 0, 1], "a gap starts a new segment")
check(!store.isStale("a", now: at(160)) && store.isStale("a", now: at(161)) && store.isStale("b", now: t0), "stale after 60 s")
check(store.history("a", now: at(1803)).map(\.value) == [2, 3] && store.history("a", now: at(4000)).isEmpty && store["a"] == 3, "30 minutes by now, the value stays")
store.add(Reading(deviceMs: 4000, fields: [("a", 4)]), at: at(4000))
check(store.history("a", now: at(4000)).map(\.value) == [4], "old points dropped")

// settings draft
func entry(_ key: String, _ type: ConfigType, _ min: Double, _ secret: Bool, _ value: String) -> ConfigEntry {
    ConfigEntry(meta: ConfigMeta(key: key, type: type, min: min, max: 64, secret: secret), value: value)
}
let entries = [entry("wifi1_pass", .str, 0, true, "***"), entry("ble_pin", .int, 0, true, "***"), entry("v_awake", .real, 6, false, "13.2")]
var draft = ConfigDraft()
check(draft.isEmpty && draft.text(entries[0]) == "" && draft.text(entries[2]) == "13.2" && draft.changes(entries).isEmpty, "untouched")
draft.set(entries[0], ""); draft.set(entries[2], "13"); draft.set(entries[2], "13.2")
check(draft.isEmpty && draft.changes(entries).isEmpty, "an empty secret field leaves the secret, an edit taken back is none")
draft.set(entries[2], "13,5"); draft.clear("wifi1_pass"); draft.clear("ble_pin"); draft.set(entries[0], "")
check(draft.changes(entries) == ["v_awake": "13.5", "wifi1_pass": ""] && draft.problems(entries).isEmpty, "cleared where allowed: \(draft.changes(entries))")
draft.set(entries[0], "new"); draft.set(entries[2], "99")
check(draft.changes(entries)["wifi1_pass"] == "new" && !draft.isCleared("wifi1_pass") && draft.problems(entries).count == 1
      && draft.problems(entries)[0].hasPrefix(ConfigCatalog.label("v_awake").title + ": "), "typing again, and a problem")
draft.forget("wifi1_pass")
check(draft.changes(entries) == ["v_awake": "99"], "what the logger took over is no longer a change, the rest stays")
check(ConfigDraft.replyText(ConfigReply(key: nil, ok: true, reason: "nothing changed")) == "Nothing changed"
      && ConfigDraft.replyText(ConfigReply(key: "ble_pin", ok: false, reason: "value not allowed")) == "PIN: value not allowed"
      && ConfigDraft.replyText(ConfigReply(key: nil, ok: false, reason: "connection lost")) == "Could not save: connection lost", "reply texts")

// sums and export
var utc = Calendar(identifier: .gregorian)
utc.timeZone = TimeZone(identifier: "UTC")!
let jan = 1_767_225_600.0      // 2026-01-01 00:00 UTC
let kept2 = [
    Summary(line: "trip 1 duration_s=600i,distance_km=10,energy_kwh=2,recup_kwh=0.5,start_utc_s=\(Int(jan))i", now: t0),
    Summary(line: "trip 2 duration_s=300i,distance_km=30,start_utc_s=\(Int(jan) + 3600)i", now: t0),
    Summary(line: "charge 3 duration_s=60i,energy_kwh=40,dc=1i,start_utc_s=\(Int(jan) + 40 * 86400)i", now: t0),
    Summary(line: "charge 4 duration_s=60i,energy_kwh=10,dc=0i", now: t0, fresh: false),
].compactMap { $0 }
let total = TripStats(kept2)
check(total.trips == 2 && total.distanceKm == 40 && total.energyKwh == 2, "trip sums")
check(total.consumption == 20, "consumption only from trips with both: \(String(describing: total.consumption))")
check(total.charges == 2 && total.acKwh == 10 && total.dcKwh == 40 && total.cost(perKwh: 0.5) == 25, "charge sums")
let months = TripStats.months(kept2, calendar: utc)
check(months.count == 2 && months[0].stats.charges == 1 && months[1].stats.trips == 2 && months[1].start == Date(timeIntervalSince1970: jan), "months, newest first")
check(TripStats([]).consumption == nil, "no consumption without distance")
let rows = TripStats.csv(kept2).components(separatedBy: "\r\n")
check(rows.count == 6 && rows[0].hasPrefix("start,kind,duration_s,soc_start,") && rows[5] == "", "csv rows")
check(rows[1].hasPrefix("2026-01-01T00:00:00Z,trip,600,,,,,10,2,0.5,") && rows[4].hasPrefix(",charge,60,"), "csv cells: \(rows[1])")
check(rows.dropLast().allSatisfy { $0.split(separator: ",", omittingEmptySubsequences: false).count == 25 }, "csv columns line up")
check(TripStats.csvField("a,\"b\"") == "\"a,\"\"b\"\"\"" && TripStats.csvField("plain") == "plain", "csv escaping")

// hills: 300 m up, 200 m down with 2600 kg
func hills(_ fields: String, mass: Double = 2600) -> Hills? {
    Summary(line: "trip 1 duration_s=600i,\(fields)", now: t0).flatMap { Hills($0.reading, massKg: mass) }
}
let hill = hills("distance_km=10,energy_kwh=2.5,climb_m=300,descent_m=200,recup_eff_pct=90")
check(hill.map { abs($0.energyKwh - 1.0101) < 0.001 && abs($0.flatPer100km! - 14.899) < 0.01 } == true, "hills: \(String(describing: hill))")
check(hills("distance_km=10,climb_m=0,descent_m=300").map { $0.energyKwh < -1.9 && $0.flatPer100km == nil } == true, "only downhill, efficiency and energy unknown")
check(hills("distance_km=0.4,energy_kwh=0.1,climb_m=5,descent_m=5")?.flatPer100km == nil && hills("distance_km=10") == nil
      && hills("climb_m=5,descent_m=5", mass: 0) == nil, "hills: too short, no height, no weight")

// time to a charge level
func minutes(_ target: Double, soc: Double? = 50, kw: Double? = 11, content: Double? = 38.5, battery: Double? = 60) -> Double? {
    ChargeEstimate.minutes(to: target, soc: soc, powerKw: kw, energyContentKwh: content, batteryKwh: battery)
}
check(abs((minutes(80) ?? 0) - 126) < 1e-9 && abs((minutes(100) ?? 0) - 210) < 1e-9, "from the energy content: \(String(describing: minutes(80)))")
check(abs((minutes(80, content: nil) ?? 0) - 0.3 * 60 / 11 * 60) < 1e-9 && minutes(40) == 0, "from the battery capacity, already there")
check(minutes(80, kw: 0.2) == nil && minutes(80, kw: -20) == nil && minutes(80, soc: nil) == nil && minutes(80, content: 1000, battery: nil) == nil, "no guess")
check(minutes(90, kw: 100) == nil && minutes(80, kw: 100) != nil, "DC above 80 %")

// sniffer: the list is capped, the counting is not
var long = SniffDecoder()
for i in 0..<6000 {
    long.frame(SniffFrame(t: Double(i), id: 0x710, ext: false, data: [3, 0x22, 0xF1, 0x87]))
    long.frame(SniffFrame(t: Double(i) + 0.01, id: 0x77A, ext: false, data: [4, 0x62, 0xF1, 0x87, 0x31]))
}
check(long.rows.count <= 5500 && long.requests == 6000 && long.rows.last?.a != nil && zip(long.rows, long.rows.dropFirst()).allSatisfy { $0.id < $1.id }, "capped: \(long.rows.count)")

// Car2X hazards: sub-causes, cancellation and expiry
check(DenmParser.Cause(causeCode: 14, subCauseCode: 2).sublabel == "(wrong direction)"
      && DenmParser.Cause(causeCode: 26, subCauseCode: 1).sublabel == "(maintenance)", "wrong-way and slow vehicle")
/// A DENM "stationary vehicle" in the logger's stream format.
func denm(cancel: Bool = false, validity: Int? = nil) -> Data {
    var bits: [Int] = []
    func put(_ v: Int, _ n: Int) { for i in stride(from: n - 1, through: 0, by: -1) { bits.append(i < 63 ? v >> i & 1 : 0) } }
    put(1, 1); put(0, 2); put(0, 1)                                         // situation container
    put(cancel ? 1 : 0, 1); put(0, 2); put(validity == nil ? 0 : 1, 1); put(0, 1)
    put(0, 48); put(0, 84)
    if cancel { put(0, 1) }
    put(900_000_000 + 481_000_000, 31); put(1_800_000_000 + 91_000_000, 32); put(0, 36); put(900_001, 20); put(0, 4)
    if let validity { put(validity, 17) }
    put(5, 8); put(0, 7); put(94, 8); put(2, 8)
    let body = stride(from: 0, to: bits.count, by: 8).map { i in (0..<8).reduce(UInt8(0)) { $0 << 1 | UInt8(i + $1 < bits.count ? bits[i + $1] : 0) } }
    var f: [UInt8] = [0x88, 0, 0, 0] + [UInt8](repeating: 0xFF, count: 6) + [2, 0, 0, 0, 0, 1] + [UInt8](repeating: 0xFF, count: 6) + [0, 0]
    f += [0xAA, 0xAA, 3, 0, 0, 0, 0x89, 0x47, 0x11, 0, 5, 1, 0x20, 0x50, 0, 0, 0, 0, 0, 0]
    f += [0x14, 0, 0, 0, 0, 0, 0, 1] + [UInt8](repeating: 0, count: 20) + [0x07, 0xD2, 0, 0, 2, 1, 0, 0, 0, 7]
    f += body
    return Data("ITS5".utf8) + Data([0, 0, 0, 0, 0, 0, 0, 0, UInt8(f.count & 0xFF), UInt8(f.count >> 8)]) + Data(f)
}
let hz = Car2X()
let now = Date()
hz.feed(denm(), now: now)
check(hz.stations.values.first?.denmCause == DenmParser.Cause(causeCode: 94, subCauseCode: 2), "DENM read: \(String(describing: hz.stations.values.first?.denmCause))")
check(hz.stations.values.first?.denmUntil == now.addingTimeInterval(600), "valid for 10 minutes by default")
hz.feed(denm(cancel: true), now: now)
check(hz.stations.values.first?.denmCause == nil && hz.stations.values.first?.msgType == .unknown, "cancelled")
hz.feed(denm(validity: 5), now: now)
check(hz.stations.values.first?.denmCause != nil, "back")
hz.feed(Data(), now: now.addingTimeInterval(40))
check(hz.stations.values.first?.denmCause == nil, "lapsed")

// what the daily screens say
let t = Date(timeIntervalSince1970: 1_800_000_000)
func ago(_ s: Double) -> String { CarSummary.age(t.addingTimeInterval(-s), now: t) }
check([ago(3), ago(40), ago(720), ago(10800), CarSummary.age(nil, now: t)] == ["now", "40 s ago", "12 min ago", "3 h ago", "never"], "ages")
check(ago(200_000).contains("ago") == false, "older than a day: the date")
func power(_ kw: Double?, charge: Int? = -1, speed: Double? = 50) -> String { CarSummary.powerLine(kw: kw, chargeS: charge, speed: speed)?.text ?? "" }
check(power(-18.3).hasPrefix("Using ") && power(25).hasPrefix("Regenerating ") && power(11, charge: 60).hasPrefix("Charging ")
      && power(11, speed: nil).hasPrefix("Charging ") && power(11, speed: 0).hasPrefix("Charging ") && power(0.1) == "" && power(nil) == "", "power in words")
check(CarSummary.isCharging(powerKw: nil, chargeS: 0, speed: nil) && !CarSummary.isCharging(powerKw: -2, chargeS: -1, speed: 0)
      && !CarSummary.isCharging(powerKw: 25, chargeS: nil, speed: 80), "charging or not")
check(CarSummary.chargeTime(minutes: 80, now: t)?.hasPrefix("about 1 h 20 min, at ") == true && CarSummary.chargeTime(minutes: 120, now: t)?.hasPrefix("about 2 h, at ") == true
      && CarSummary.chargeTime(minutes: 0, now: t) == nil && CarSummary.chargeTime(minutes: nil, now: t) == nil, "charge time")
check(CarSummary.spreadMillivolts(max: 3.912, min: 3.9) == 12 && CarSummary.spreadMillivolts(max: 3.9, min: nil) == nil, "cell spread")
check(CarSummary.batteryLine(tempMin: 21, tempMax: 24, cellMax: 3.912, cellMin: 3.9) == "21 to 24 °C · cell spread 12 mV"
      && CarSummary.batteryLine(tempMin: nil, tempMax: nil, cellMax: nil, cellMin: nil) == nil, "battery line")
func note(_ json: String, ready: Bool = true) -> CarSummary.SessionNote? {
    guard case .status(let s) = LoggerMessage.parse("status {\"vbat\":14,\"pending\":false,\"wifi\":\"\",\"upload_s\":-1,\"uptime_s\":1,\"rounds\":1,\"fw\":\"1\",\"heap\":1,\"pairing\":false,\"vehicle\":\"v\"," + json + "}") else { return nil }
    return CarSummary.session(ready: ready, status: s, statusAt: t)
}
check(note(#""state":"active","trip_s":60,"charge_s":-1"#)?.text.hasPrefix("Trip being recorded since ") == true, "trip line")
check(note(#""state":"active","trip_s":-1,"charge_s":60"#)?.text.hasPrefix("Charge being recorded since ") == true, "charge line")
check(note(#""state":"sleep""#)?.tone == .parked && note(#""state":"bench""#) == nil && note(#""state":"active""#, ready: false)?.text.hasPrefix("Not connected") == true, "no session")
let sections = CarSummary.sections(Summary.newestFirst(kept2), calendar: utc)
check(sections.map(\.items.count) == [1, 2, 1] && sections[1].month == Date(timeIntervalSince1970: jan) && sections[2].month == nil, "month sections, undated last")
check(CarSummary.missText(MissReason(cause: .noAnswer)) == "No answer" && CarSummary.missText(MissReason(cause: .refused, dropped: true)).hasSuffix("only once a minute"), "miss reasons")

// fault codes: the codes themselves, the logger's lines, and where a scan stands
let p0 = FaultCode("0A1F00", status: "09")
check(p0?.text == "P0A1F-00" && p0?.activeNow == true && p0?.confirmed == true && p0?.pending == false && p0?.warningLamp == false, "fault code \(p0?.text ?? "")")
check(FaultCode("512345", status: "84")?.text == "C1123-45" && FaultCode("A00001", status: "00")?.text == "B2000-01" && FaultCode("F3ffAB", status: "00")?.text == "U33FF-AB", "letters and digits")
check(FaultCode("512345", status: "84")?.statusText == "sporadic, not active now, pending, warning lamp" && p0?.statusText == "active now, confirmed", "status words")
check(FaultCode("12345", status: "00") == nil && FaultCode("+12345", status: "00") == nil && FaultCode("123456", status: "1") == nil, "broken codes refused")
check(LoggerMessage.parse("dtc BMS 2") == .faultUnit(FaultUnit(ecu: "BMS", answer: .stored(2))) && LoggerMessage.parse("dtc GW none") == .faultUnit(FaultUnit(ecu: "GW", answer: .silent))
      && LoggerMessage.parse("dtc GW refused") == .faultUnit(FaultUnit(ecu: "GW", answer: .refused)) && LoggerMessage.parse("dtc-code BMS 0A1F00 09") == .faultCode(ecu: "BMS", p0!)
      && LoggerMessage.parse("dtc-end 2 1") == .faultsEnd && LoggerMessage.parse("dtc BMS x") == .unknown("dtc BMS x"), "dtc lines")
let scanner = LoggerSession(sniffer: sn, summaryFile: sums, snapshotFile: snap)
_ = scanner.apply("dtc BMS 1", now: t0)
check(scanner.faultScan == .idle && scanner.faultUnits.isEmpty, "answers nobody asked for")
scanner.beginFaultScan()
for l in ["ok dtc start", "dtc BMS 2", "dtc-code BMS 512345 08", "dtc-code BMS 0A1F00 09", "dtc GW none", "dtc-end 2 1"] { _ = scanner.apply(l, now: t0) }
check(scanner.faultScan == .done(t0) && scanner.faultUnits.map(\.ecu) == ["BMS", "GW"] && scanner.faultUnits[0].codes.map(\.text) == ["P0A1F-00", "C1123-45"]
      && scanner.faultUnits[0].note == nil && scanner.faultUnits[1].note == "No answer", "scan done, active first")
let report = FaultUnit.report(scanner.faultUnits, at: t0)
check(report.contains("BMS\n  P0A1F-00  active now, confirmed") && report.contains("GW\n  No answer"), "report: \(report)")
scanner.beginFaultScan()
_ = scanner.apply("err dtc car not reachable", now: t0)
check(scanner.faultScan == .failed("car not reachable") && scanner.faultUnits.isEmpty && scanner.replies.isEmpty, "scan refused")
scanner.beginFaultScan()
_ = scanner.apply("err unknown command", now: t0)
if case .failed(let why) = scanner.faultScan { check(why.contains("needs a logger update"), why) } else { check(false, "old firmware") }
scanner.beginFaultScan()
_ = scanner.apply("dtc BMS 3", now: t0)
scanner.disconnected(now: t0)
check(scanner.faultScan == .failed("Connection lost while reading") && scanner.faultUnits.first?.note == "0 of 3 codes arrived", "scan lost with the connection")
let scan1 = scanner.beginFaultScan(), scan2 = scanner.beginFaultScan()
scanner.faultScanTimedOut(scan1)
check(scanner.faultScan == .running, "an earlier scan's time limit does not end this one")
scanner.faultScanTimedOut(scan2)
check(scanner.faultScan == .failed("The logger stopped answering. Read them again."), "a scan without its last line ends")
scanner.forget()
check(scanner.faultScan == .idle && scanner.faultUnits.isEmpty, "forget clears the codes")

// the logger's newer status keys, all optional
if case .status(let s) = LoggerMessage.parse(String(st.dropLast()) + #","buf_pct":40,"lost":3,"upload_err":"no route","reset":"brownout"}"#) {
    check(s.buf_pct == 40 && s.lost == 3 && s.upload_err == "no route" && s.reset == "brownout", "newer status keys")
} else { check(false, "newer status parsed") }

// which firmware is newer
func rel(_ a: String?, _ b: String) -> FirmwareImage.Relation { FirmwareImage.relation(installed: a, offered: b) }
check(rel("1.2.0+abc", "1.2.0+abc") == .same && rel("1.2.0+abc", "1.10.0+def") == .newer && rel("1.3.0+abc", "1.2.9+def") == .older
      && rel("1.2.0+abc", "1.2.0+def") == .otherBuild && rel(nil, "1.2.0") == .unknown && rel("mock", "1.2.0") == .newer, "firmware versions")

// the settings page shows every group it knows of
check(ConfigCatalog.labels.values.allSatisfy { (ConfigCatalog.mainSections + ConfigCatalog.advancedSections).contains($0.section) }
      && ConfigCatalog.advancedSections.contains(ConfigCatalog.label("new_key").section), "every setting has a page")

// upload through the phone (PROTOCOL.md)
var upAsm = UploadAssembler()
check(UploadAssembler.handles("up 17 influx https://influx.example.org/x")
      && UploadAssembler.handles("+signals a=1")
      && UploadAssembler.handles("up-end 17 10")
      && !UploadAssembler.handles("live 1 a=1")
      && !UploadAssembler.handles("ok relay"), "upload line routing")
check(upAsm.feed("+orphan line") == .none, "orphan + line dropped")

let protoUp = [
    "up 17 influx https://influx.example.org/api/v3/write_lp?db=car&precision=millisecond&no_sync=true",
    "+signals,vehicle=idbuzz soc_raw=180,voltage_v=398.5 1766740000000",
    "+cam,vehicle=idbuzz speed=13.9 1766740000400",
]
for l in protoUp { check(upAsm.feed(l) == .none, "assembling PROTOCOL.md example: \(l)") }
let protoRes = upAsm.feed("up-end 17 109")
let expectedBody = "signals,vehicle=idbuzz soc_raw=180,voltage_v=398.5 1766740000000\ncam,vehicle=idbuzz speed=13.9 1766740000400\n"
if case .request(let req) = protoRes {
    check(req.id == 17 && req.kind == .influx && req.body == Data(expectedBody.utf8) && req.body.count == 109, "PROTOCOL.md 109-byte body")
    if let built = PhoneUploadProtocol.buildRequest(req, server: "https://influx.example.org:443", token: "tok_secret") {
        check(built.httpMethod == "POST"
              && built.value(forHTTPHeaderField: "Content-Type") == "text/plain; charset=utf-8"
              && built.value(forHTTPHeaderField: "Authorization") == "Bearer tok_secret"
              && built.httpBody == Data(expectedBody.utf8), "influx POST request with bearer token")
    } else { check(false, "same server with default port matches") }
    if let noTok = PhoneUploadProtocol.buildRequest(req, server: "https://influx.example.org", token: "") {
        check(noTok.value(forHTTPHeaderField: "Authorization") == nil, "empty influx token omits Authorization header")
    } else { check(false, "influx request without token") }
    check(PhoneUploadProtocol.buildRequest(req, server: "https://other.example.org", token: "tok") == nil, "other host rejected")
    check(PhoneUploadProtocol.buildRequest(req, server: "https://influx.example.org:8443", token: "tok") == nil, "other port rejected")
    check(PhoneUploadProtocol.buildRequest(req, server: "http://influx.example.org", token: "tok") == nil, "other scheme rejected")
} else { check(false, "PROTOCOL.md example assembled") }

// missing line gives -2 incomplete
_ = upAsm.feed(protoUp[0])
_ = upAsm.feed(protoUp[1])
let incomplete = upAsm.feed("up-end 17 109")
check(incomplete == .error(id: 17, text: "incomplete"), "missing line gives incomplete")
if case .error(let id, let why) = incomplete {
    check(PhoneUploadProtocol.formatReply(id: id, status: -2, text: why) == "up 17 -2 incomplete", "incomplete reply format")
}

// unrelated lines in between do no harm (UploadAssembler ignores non-up lines)
_ = upAsm.feed(protoUp[0])
_ = upAsm.feed(protoUp[1])
check(upAsm.feed("live 5321000 soc_pct=73.4") == .none, "live line in between ignored")
_ = upAsm.feed(protoUp[2])
if case .request(let req2) = upAsm.feed("up-end 17 109") {
    check(req2.body == Data(expectedBody.utf8), "body intact with live line in between")
} else { check(false, "live line broke assembly") }

// new up replaces an unfinished one
_ = upAsm.feed("up 17 influx https://influx.example.org/write")
_ = upAsm.feed("+old line")
_ = upAsm.feed("up 18 influx https://influx.example.org/write")
_ = upAsm.feed("+new line")
check(upAsm.feed("up-end 17 9") == .none, "stale up-end for replaced request ignored")
if case .request(let req3) = upAsm.feed("up-end 18 9") {
    check(req3.id == 18 && String(decoding: req3.body, as: UTF8.self) == "new line\n", "new up replaces unfinished one")
} else { check(false, "replaced request did not complete") }

// unfinished body size limit (64 KB)
_ = upAsm.feed("up 19 influx https://influx.example.org/write")
let bigChunk = "+" + String(repeating: "x", count: 40000)
_ = upAsm.feed(bigChunk)
_ = upAsm.feed(bigChunk)
check(upAsm.feed("up-end 19 80002") == .error(id: 19, text: "incomplete"), "body over 64 KB rejected")

// jolt token injection and escaping (only first "token":"")
let joltBody = Data(#"{"token":"","msg":"hi","nested":{"token":""}}"#.utf8)
let joltReq = UploadRequest(id: 21, kind: .jolt, url: URL(string: "https://jolt.example.org/api")!, body: joltBody)
let weirdToken = "a\"b\\c\nd"
if let built = PhoneUploadProtocol.buildRequest(joltReq, server: "https://jolt.example.org", token: weirdToken) {
    let bodyStr = String(decoding: built.httpBody ?? Data(), as: UTF8.self)
    check(built.value(forHTTPHeaderField: "Content-Type") == "application/json"
          && built.value(forHTTPHeaderField: "Authorization") == nil
          && bodyStr == #"{"token":"a\"b\\c\nd","msg":"hi","nested":{"token":""}}"#,
          "jolt token filled and escaped once: \(bodyStr)")
} else { check(false, "jolt request build") }

// reply formatting: umlauts, line breaks, control chars, length limits, token redaction
let longUmlauts = String(repeating: "äöüß\n", count: 25) + "\r\t\u{07}"
let reply = PhoneUploadProtocol.formatReply(id: 17, status: 400, text: longUmlauts)
let replyPayload = String(reply.dropFirst("up 17 400 ".utf8.count))
check(reply.hasPrefix("up 17 400 ")
      && !reply.contains("\n") && !reply.contains("\r") && !reply.contains("\t") && !reply.contains("\u{07}")
      && replyPayload.utf8.count <= 90
      && reply.utf8.count < 200
      && String(decoding: Data(reply.utf8), as: UTF8.self) == reply, "long umlaut reply clipped cleanly: \(replyPayload.utf8.count) B")
let secretTok = "super_secret_token_123"
let redacted = PhoneUploadProtocol.formatReply(id: 17, status: -1, text: "bad token \(secretTok)", redact: secretTok)
check(!redacted.contains(secretTok) && redacted.contains("***"), "token redacted from reply")
let redactedErr = PhoneUploadProtocol.sanitizeError("echo \(secretTok)", redact: secretTok)
check(!redactedErr.contains(secretTok), "token redacted from error")

// relay command offers
let srvBoth: [UploadKind: String] = [.influx: "https://influx.example.org", .jolt: "https://jolt.example.org"]
let srvOne: [UploadKind: String] = [.influx: "https://influx.example.org"]
let srvHttp: [UploadKind: String] = [.influx: "http://influx.example.org", .jolt: "https://jolt.example.org"]
check(PhoneUploadProtocol.relayCommand(enabled: true, servers: [:], joltRejected: false) == "relay", "relay none")
check(PhoneUploadProtocol.relayCommand(enabled: true, servers: srvOne, joltRejected: false) == "relay influx", "relay one")
check(PhoneUploadProtocol.relayCommand(enabled: true, servers: srvBoth, joltRejected: false) == "relay influx jolt", "relay two")
check(PhoneUploadProtocol.relayCommand(enabled: false, servers: srvBoth, joltRejected: false) == "relay", "relay switched off")
check(PhoneUploadProtocol.relayCommand(enabled: true, servers: srvBoth, joltRejected: true) == "relay influx", "relay after jolt 401")
check(PhoneUploadProtocol.relayCommand(enabled: true, servers: srvHttp, joltRejected: false) == "relay jolt", "relay skips http://")

// the uploader itself, against a server that answers as told
final class Server: URLProtocol {
    static var status = 204, answer = "", asked: [URLRequest] = []
    override class func canInit(with request: URLRequest) -> Bool { true }
    override class func canonicalRequest(for request: URLRequest) -> URLRequest { request }
    override func stopLoading() {}
    override func startLoading() {
        Self.asked.append(request)
        let url = request.url!
        if Self.status < 0 { client?.urlProtocol(self, didFailWithError: URLError(.notConnectedToInternet)); return }
        let r = HTTPURLResponse(url: url, statusCode: Self.status, httpVersion: "HTTP/1.1", headerFields: nil)!
        client?.urlProtocol(self, didReceive: r, cacheStoragePolicy: .notAllowed)
        client?.urlProtocol(self, didLoad: Data(Self.answer.utf8))
        client?.urlProtocolDidFinishLoading(self)
    }
}
let mocked = URLSessionConfiguration.ephemeral
mocked.protocolClasses = [Server.self]
let uploader = PhoneUploader(config: mocked)
var said: [String] = [], offers: [String] = []
uploader.onReply = { said.append($0) }
uploader.onRelayChanged = { offers.append(uploader.relayCommand()) }
func handOver(_ id: Int, _ kind: String = "influx") {
    let l = kind == "jolt" ? #"+{"token":"","soc":70}"# : "+a b=1 1"
    for l in ["up \(id) \(kind) https://\(kind).example.org/x?db=car", l, "up-end \(id) \(l.utf8.count)"] { uploader.handle(l) }
}
func ask(_ id: Int, _ status: Int, _ answer: String = "", to kind: String = "influx") -> [String] {
    said = []; Server.asked = []; Server.status = status; Server.answer = answer
    handOver(id, kind)
    let end = Date() + 5
    while said.isEmpty && Date() < end { RunLoop.main.run(until: Date() + 0.02) }
    RunLoop.main.run(until: Date() + 0.1)
    return said
}
uploader.enabled = true
uploader.save(kind: .influx, server: "https://influx.example.org", token: " tok\n")
uploader.save(kind: .jolt, server: "https://jolt.example.org", token: "jtok")
check(offers.last == "relay influx jolt", "both offered: \(offers)")
check(ask(1, 204) == ["up 1 204"] && Server.asked.first?.value(forHTTPHeaderField: "Authorization") == "Bearer tok"
      && uploader.lastSuccess[.influx] != nil, "taken: \(said)")
let late = #"{"data":[""# + String(repeating: "x", count: 600) + #""],"error":"partial write of line protocol occurred"}"#
check(ask(2, 400, late).first?.hasPrefix("up 2 400 partial write of line") == true, "the words the logger looks for come through: \(said)")
check(ask(3, 302, "moved") == ["up 3 302 moved"], "a redirect goes back as it is: \(said)")
check(ask(4, 500, "tok is wrong") == ["up 4 500 *** is wrong"] && uploader.lastError[.influx] == "HTTP 500: *** is wrong", "no token in an answer: \(said)")
check(ask(5, -1).first?.hasPrefix("up 5 -1 ") == true, "no connection is told: \(said)")
said = []; Server.status = 204
handOver(6); uploader.disconnected(); RunLoop.main.run(until: Date() + 0.5)
check(said.isEmpty, "nothing after the connection is gone: \(said)")
handOver(7); handOver(8); RunLoop.main.run(until: Date() + 0.5)
check(said == ["up 8 204"], "only the newest request is answered: \(said)")
check(ask(9, 401, to: "jolt") == ["up 9 401"] && offers.last == "relay influx" && uploader.joltRejected, "jolt's 401: \(said) \(offers)")
check(PhoneUploader(config: mocked).relayCommand() == "relay influx", "not offered again after a restart of the app")
uploader.save(kind: .jolt, server: "https://jolt.example.org", token: "new")
check(offers.last == "relay influx jolt", "a new token: \(offers)")
Keychain.refuses = true
uploader.save(kind: .influx, server: "https://other.example.org", token: "tok2")
Keychain.refuses = false
check(uploader.host(of: .influx) == "influx.example.org" && uploader.lastError[.influx] != nil, "the old token never goes to a new server")
Keychain.remove("jolt")
check(PhoneUploader(config: mocked).relayCommand() == "relay influx", "no jolt without its token")
uploader.enabled = false
check(ask(10, 204) == ["up 10 -2 switched off"] && Server.asked.isEmpty && offers.last == "relay", "switched off: \(said)")
let login = URL(string: "https://influx.example.org/login")!
var followed: URLRequest? = URLRequest(url: login)
uploader.urlSession(.shared, task: URLSession.shared.dataTask(with: login),
                    willPerformHTTPRedirection: HTTPURLResponse(url: login, statusCode: 302, httpVersion: nil, headerFields: nil)!,
                    newRequest: URLRequest(url: login)) { followed = $0 }
check(followed == nil, "a redirect is not followed: a sign-in page's 200 is no upload")
uploader.remove(kind: .influx); uploader.remove(kind: .jolt)
check(uploader.servers.isEmpty && Keychain.kept.isEmpty, "removed")

print("\(checks) checks, \(failures) failed")
exit(failures == 0 ? 0 : 1)
