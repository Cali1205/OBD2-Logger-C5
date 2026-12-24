/* Passive UDS decoder for the sniffer: CAN frames in, transactions (request + answer), notes and DID values out.
 * A port of the decoder in 3_firmware/main/sniff.html (the WLAN sniffer's panel), checked against the same
 * capture in pc_check. Free of UI, so it builds and is tested anywhere. */
import Foundation

/// One CAN frame. `t`: seconds on the logger's clock since sniffing started.
struct SniffFrame: Equatable {
    var t: Double
    var id: UInt32
    var ext: Bool
    var data: [UInt8]

    /// The logger's stream line: "c 12.345678 17FC0076#0322F19055555555"
    static func parse(logger line: String) -> SniffFrame? {
        let p = line.split(separator: " ", maxSplits: 2)
        guard p.count == 3, p[0] == "c", let t = Double(p[1]) else { return nil }
        return frame(t: t, body: p[2])
    }

    /// "17FC0076#0322F190…": classic CAN only, at most 8 data bytes
    static func frame(t: Double, body: Substring) -> SniffFrame? {
        guard let hash = body.firstIndex(of: "#") else { return nil }
        let idText = body[..<hash], hex = Array(body[body.index(after: hash)...].utf8)
        guard !idText.isEmpty, let id = UInt32(idText, radix: 16), hex.count % 2 == 0, hex.count <= 16 else { return nil }
        var data: [UInt8] = []
        var i = 0
        while i < hex.count {
            guard let hi = nibble(hex[i]), let lo = nibble(hex[i + 1]) else { return nil }
            data.append(hi << 4 | lo); i += 2
        }
        return SniffFrame(t: t, id: id, ext: idText.count > 3, data: data)
    }

    /// candump format, as SavvyCAN, python-can and the WLAN sniffer's panel read it
    var candump: String { "(\(UDS.time(t))) can0 \(UDS.hexId(id, ext: ext))#\(data.map { UDS.hex2($0) }.joined())" }

    private static func nibble(_ c: UInt8) -> UInt8? {
        switch c {
        case 0x30...0x39: return c - 0x30
        case 0x41...0x46: return c - 0x37
        case 0x61...0x66: return c - 0x57
        default: return nil
        }
    }
}

/// A request and its answer, or a note typed during the recording.
struct SniffTx: Identifiable, Equatable {
    enum Kind { case tx, note }
    let id: Int
    var kind: Kind
    var t: Double
    var req: UInt32?                 // nil: an answer whose request was not seen
    var ext = false
    var q: [UInt8] = []              // the request (UDS bytes)
    var text: String                 // "ReadDID F190", or the note
    var write = false                // changes something in the car (orange in the list)
    var a: [UInt8]?                  // the answer
    var rid: UInt32?                 // where the answer came from
    var rt: Double?                  // when
    var pending = 0                  // "response pending" (NRC 78) so far

    var isNegative: Bool { a?.first == 0x7F }
    var latencyMs: Int? { rt.map { Int((($0 - t) * 1000).rounded()) } }
    var did: UInt16? { q.count == 3 && q[0] == 0x22 ? UInt16(q[1]) << 8 | UInt16(q[2]) : nil }
    /// what is worth showing of the answer: the value of a DID read, else everything
    var shownAnswer: [UInt8]? { guard let a else { return nil }; return did != nil && !isNegative ? Array(a.dropFirst(3)) : a }
}

/// The last value of one data identifier of one control unit.
struct SniffDid: Identifiable, Equatable {
    let id: String                   // "<request id>:<did>", decimal, as the panel names them
    let req: UInt32
    let ext: Bool
    let did: UInt16
    var val: [UInt8]
    var prev: [UInt8]?
    var reads = 0
    var changes = 0
    var t: Double
    var changedAt: Double?
    var written = false
}

struct SniffDecoder {
    private static let keepRows = 5000           // a recording's file keeps everything
    private(set) var rows: [SniffTx] = []
    private var droppedRows = 0
    private var droppedRequests = 0
    private(set) var dids: [String: SniffDid] = [:]
    private(set) var pair: [UInt32: UInt32] = [:]          // answer id -> request id, learnt
    private(set) var clock: (t: Double, date: Date)?        // from a "#clock" note
    private(set) var lastT: Double = 0
    private var asm: [UInt32: (t: Double, len: Int, buf: [UInt8], sn: Int)] = [:]
    private var open: [(req: UInt32, row: Int)] = []        // open requests in the order they came, like a JS Map

    /// One candump line: a frame, or "(t) note <text>".
    mutating func line(_ s: String) {
        let s = s.trimmingCharacters(in: .whitespaces)
        guard s.hasPrefix("("), let close = s.firstIndex(of: ")") else { return }
        let ts = s[s.index(after: s.startIndex)..<close].split(separator: ".", omittingEmptySubsequences: false)
        guard ts.count == 2, let sec = Double(ts[0]), let frac = Double(ts[1]) else { return }
        let t = sec + frac / 1e6
        let rest = s[s.index(after: close)...].drop { $0 == " " }
        let word = rest.prefix { $0 != " " }
        let tail = rest.dropFirst(word.count).dropFirst()
        if word == "note" { note(t: t, text: String(tail)); return }
        if let f = SniffFrame.frame(t: t, body: tail) { frame(f) }
    }

    mutating func note(t: Double, text: String) {
        if text.hasPrefix("#clock ") {
            if let d = UDS.isoDate(String(text.dropFirst(7))) { clock = (t, d) }
            return
        }
        rows.append(SniffTx(id: nextId, kind: .note, t: t, text: text))
        trim()
    }

    /// All requests so far, also the ones no longer kept.
    var requests: Int { droppedRequests + rows.filter { $0.kind == .tx }.count }
    private var nextId: Int { droppedRows + rows.count }

    private mutating func trim() {
        guard rows.count > Self.keepRows + 500 else { return }      // in chunks, not on every row
        let n = rows.count - Self.keepRows
        droppedRequests += rows.prefix(n).filter { $0.kind == .tx }.count
        droppedRows += n
        rows.removeFirst(n)
        open = open.compactMap { $0.row >= n ? (req: $0.req, row: $0.row - n) : nil }
    }

    mutating func frame(_ f: SniffFrame) {
        lastT = max(lastT, f.t)
        let b = f.data
        guard let b0 = b.first else { return }
        switch b0 >> 4 {
        case 0:
            let n = Int(b0 & 15)
            if n > 0 && n < b.count { msg(f.t, f.id, f.ext, Array(b[1...n])) }
        case 1 where b.count == 8:
            asm[f.id] = (f.t, Int(b0 & 15) << 8 | Int(b[1]), Array(b[2...]), 1)
        case 2:
            guard var a = asm[f.id] else { return }
            if Int(b0 & 15) != a.sn & 15 { asm[f.id] = nil; return }      // lost a frame: drop the message
            a.sn += 1; a.buf += b.dropFirst()
            if a.buf.count >= a.len { asm[f.id] = nil; msg(a.t, f.id, f.ext, Array(a.buf.prefix(a.len))) }
            else { asm[f.id] = a }
        default: break
        }
        trim()
    }

    private mutating func msg(_ t: Double, _ id: UInt32, _ ext: Bool, _ d: [UInt8]) {
        guard let d0 = d.first else { return }
        if d0 & 0x40 == 0 {                                                  // a request
            let (text, w) = UDS.describe(d)
            rows.append(SniffTx(id: nextId, kind: .tx, t: t, req: id, ext: ext, q: d, text: text, write: w))
            setOpen(id, rows.count - 1)
            return
        }
        let sid = d0 == 0x7F ? (d.count > 1 ? d[1] : 0) : d0 &- 0x40
        var ri: Int?
        if let p = pair[id], let o = open.first(where: { $0.req == p }), rows[o.row].q.first == sid { ri = o.row }
        if ri == nil {                                                       // not learnt yet, or learnt wrong
            for (req, row) in open {
                let c = rows[row]
                guard c.q.first == sid, t - (c.rt ?? c.t) <= 10 else { continue }
                if UDS.expectedResponse(req) == id { ri = row; break }
                if ri == nil || c.t > rows[ri!].t { ri = row }
            }
            if let ri, let req = rows[ri].req { pair[id] = req }
        }
        if ri == nil {
            rows.append(SniffTx(id: nextId, kind: .tx, t: t, req: nil, ext: ext, text: "(no request) " + (UDS.services[sid] ?? UDS.hex2(sid))))
            ri = rows.count - 1
        } else if rows[ri!].a != nil && rows[ri!].pending == 0 {           // a second answer to one request (functional)
            var c = rows[ri!]
            c = SniffTx(id: nextId, kind: c.kind, t: c.t, req: c.req, ext: c.ext, q: c.q, text: c.text, write: c.write)
            rows.append(c); ri = rows.count - 1
        }
        let r = ri!
        rows[r].rid = id; rows[r].rt = t
        if d0 == 0x7F && d.count > 2 && d[2] == 0x78 { rows[r].pending += 1; return }
        rows[r].pending = 0; rows[r].a = d
        if let req = rows[r].req, req != 0x7DF, req != 0x18DB33F1 { open.removeAll { $0.req == req } }
        did(rows[r])
    }

    private mutating func setOpen(_ req: UInt32, _ row: Int) {
        if let i = open.firstIndex(where: { $0.req == req }) { open[i].row = row } else { open.append((req, row)) }
    }

    private mutating func did(_ r: SniffTx) {
        guard let a = r.a, let req = r.req else { return }
        let q = r.q
        var did: UInt16, val: [UInt8], wr = false
        if q.count == 3, q[0] == 0x22, a.count >= 3, a[0] == 0x62, a[1] == q[1], a[2] == q[2] {
            did = UInt16(q[1]) << 8 | UInt16(q[2]); val = Array(a.dropFirst(3))
        } else if q.count > 3, q[0] == 0x2E, a.first == 0x6E {
            did = UInt16(q[1]) << 8 | UInt16(q[2]); val = Array(q.dropFirst(3)); wr = true
        } else { return }
        let key = "\(req):\(did)"
        var e = dids[key] ?? SniffDid(id: key, req: req, ext: r.ext, did: did, val: val, t: r.t)
        if dids[key] != nil && e.val != val { e.prev = e.val; e.val = val; e.changes += 1; e.changedAt = r.t }
        e.reads += 1; e.t = r.t; e.written = e.written || wr
        dids[key] = e
    }

    private static let clockTime: DateFormatter = {
        let f = DateFormatter()
        f.dateFormat = "HH:mm:ss.SSS"
        f.timeZone = .autoupdatingCurrent
        return f
    }()

    /// Wall-clock time of a moment on the logger's clock, when known.
    func timeText(_ t: Double) -> String {
        guard let clock else { return String(format: "%.3f s", t) }
        return Self.clockTime.string(from: clock.date.addingTimeInterval(t - clock.t))
    }

    /// The flow as text, with notes as headings: for a message or a forum post.
    func transcript(names: [String: String]) -> String {
        var out: [String] = []
        if droppedRows > 0 { out.append("(\(droppedRows) earlier lines are only in the recording file)") }
        for r in rows {
            if r.kind == .note { out.append("\n### \(timeText(r.t))  \(r.text)"); continue }
            var line = "\(timeText(r.t))  \(UDS.ecuName(r.req ?? r.rid, ext: r.ext, names: names))  \(r.text)"
            if let d = r.did { let n = UDS.didName(req: r.req, did: d, names: names); if !n.isEmpty { line += " (\(n))" } }
            line += "\n    → \(UDS.hex(r.q))"
            if let a = r.a {
                if r.isNegative, a.count > 2 { line += "\n    ← NRC \(UDS.hex2(a[2])) \(UDS.nrc[a[2]] ?? "")" }
                else {
                    let shown = r.shownAnswer ?? a, text = UDS.ascii(shown)
                    line += "\n    ← \(UDS.hex(shown))" + (text.isEmpty ? "" : "  “\(text)”")
                }
                if let ms = r.latencyMs { line += "  (\(ms) ms)" }
            } else {
                line += "\n    ← " + (r.pending > 0 ? "pending" : "no answer")
            }
            out.append(line)
        }
        return out.joined(separator: "\n") + "\n"
    }
}

/// Names and rules of UDS (ISO 14229) and KWP2000, as far as the sniffer needs them.
enum UDS {
    static let services: [UInt8: String] = [0x10: "Session", 0x11: "ECUReset", 0x14: "ClearDTC", 0x19: "ReadDTC", 0x22: "ReadDID",
        0x23: "ReadMem", 0x27: "SecurityAccess", 0x28: "CommControl", 0x2C: "DefineDID", 0x2E: "WriteDID", 0x2F: "IOControl",
        0x31: "Routine", 0x34: "RequestDownload", 0x35: "RequestUpload", 0x36: "TransferData", 0x37: "TransferExit",
        0x3D: "WriteMem", 0x3E: "TesterPresent", 0x85: "DTCSetting", 0x1A: "KWP ReadEcuId", 0x21: "KWP ReadLocalId",
        0x3B: "KWP WriteLocalId"]
    private static let writes: Set<UInt8> = [0x11, 0x14, 0x27, 0x28, 0x2C, 0x2E, 0x2F, 0x31, 0x34, 0x35, 0x36, 0x37, 0x3B, 0x3D, 0x85]
    static let nrc: [UInt8: String] = [0x10: "generalReject", 0x11: "serviceNotSupported", 0x12: "subFunctionNotSupported",
        0x13: "incorrectLength", 0x14: "responseTooLong", 0x21: "busyRepeatRequest", 0x22: "conditionsNotCorrect",
        0x24: "requestSequenceError", 0x31: "requestOutOfRange", 0x33: "securityAccessDenied", 0x35: "invalidKey",
        0x36: "exceededAttempts", 0x37: "timeDelayNotExpired", 0x70: "uploadDownloadNotAccepted",
        0x72: "generalProgrammingFailure", 0x78: "responsePending", 0x7E: "subFunctionNotInSession", 0x7F: "serviceNotInSession"]
    private static let didNames: [UInt16: String] = [0xF186: "active session", 0xF187: "part number", 0xF189: "SW version",
        0xF18C: "serial number", 0xF190: "VIN", 0xF191: "HW number", 0xF197: "system name", 0xF19E: "ODX file",
        0xF1A2: "ODX version", 0xF1A3: "HW version", 0xF17C: "FAZIT", 0x0600: "coding"]
    /// control units known from the jolt MEB profile, by request identifier
    private static let ecuNames: [UInt32: String] = [0x17FC007B: "BMS", 0x746: "CLIMATE", 0x710: "AKKU11", 0x17FC0076: "VEHICLE",
        0x17FC00B9: "DCDC", 0x744: "CHARGER"]

    /// `names`: the user's own labels, "ecu:<id>" and "did:<req>:<did>".
    static func ecuName(_ id: UInt32?, ext: Bool, names: [String: String]) -> String {
        guard let id else { return "?" }
        return names["ecu:\(id)"] ?? ecuNames[id] ?? hexId(id, ext: ext)
    }

    static func didName(req: UInt32?, did: UInt16, names: [String: String]) -> String {
        guard let req else { return didNames[did] ?? "" }
        return names["did:\(req):\(did)"] ?? didNames[did] ?? ""
    }

    /// Where the answer to a request is expected from, where the rule is known. Everything else is learnt.
    static func expectedResponse(_ req: UInt32) -> UInt32? {
        if req >> 16 == 0x17FC { return 0x17FE0000 | req & 0xFFFF }
        if req >> 16 == 0x18DA { return 0x18DA0000 | (req & 0xFF) << 8 | (req >> 8 & 0xFF) }
        if (0x7E0...0x7E7).contains(req) { return req + 8 }
        return nil
    }

    static func describe(_ d: [UInt8]) -> (text: String, write: Bool) {
        guard let s = d.first else { return ("", false) }
        let name = services[s] ?? "SID " + hex2(s)
        func w2(_ i: Int) -> String { d.count > i + 1 ? hex2(d[i]) + hex2(d[i + 1]) : "" }
        let sub = d.count > 1 ? d[1] : nil
        var det = ""
        switch s {
        case 0x22: for i in stride(from: 1, to: d.count - 1, by: 2) { det += " " + w2(i) }
        case 0x2E, 0x2F: det = " " + w2(1)
        case 0x31: det = " " + ([1: "start", 2: "stop", 3: "result"][sub ?? 0] ?? hex2(sub ?? 0)) + " " + w2(2)
        case 0x27: if let sub { det = sub & 1 == 1 ? " seed level \(sub)" : " key level \(Int(sub) - 1)" }
        case 0x10: det = " " + ([1: "default", 2: "programming", 3: "extended"][sub ?? 0] ?? hex2(sub ?? 0))
        case 0x11, 0x19, 0x28, 0x3E, 0x85: if let sub { det = " " + hex2(sub) }
        default: break
        }
        return (name + det, writes.contains(s) || (s == 0x10 && sub != 1))
    }

    /// The bytes as text, if they look like text (VIN, part numbers); else "".
    static func ascii(_ a: [UInt8]) -> String {
        guard !a.isEmpty, a.allSatisfy({ ($0 >= 0x20 && $0 < 0x7F) || $0 == 0 }), a.contains(where: { $0 >= 0x30 }) else { return "" }
        return String(decoding: a.filter { $0 != 0 }, as: UTF8.self)
    }

    static func hex2(_ b: UInt8) -> String { (b < 16 ? "0" : "") + String(b, radix: 16, uppercase: true) }
    static func hex(_ a: [UInt8]) -> String { a.map(hex2).joined(separator: " ") }
    static func hexId(_ id: UInt32, ext: Bool) -> String { String(format: ext ? "%08X" : "%03X", id) }
    static func time(_ t: Double) -> String {
        let us = Int64((t * 1e6).rounded())
        return String(format: "%lld.%06lld", us / 1_000_000, us % 1_000_000)
    }

    static func isoDate(_ s: String) -> Date? {
        let f = ISO8601DateFormatter()
        f.formatOptions = [.withInternetDateTime, .withFractionalSeconds]
        if let d = f.date(from: s) { return d }
        f.formatOptions = [.withInternetDateTime]
        return f.date(from: s)
    }
}
