import XCTest
@testable import OBD2Logger

final class ProtocolTests: XCTestCase {
    func testLinesAcrossNotifications() {
        var a = LineAssembler()
        let text = Data("hello 1.2.0 OBD2-Logger\nlive 5 soc_pct=73.4\nok se".utf8)
        var lines: [String] = []
        for start in stride(from: 0, to: text.count, by: 20) { lines += a.feed(text.subdata(in: start..<min(start + 20, text.count))) }
        XCTAssertEqual(lines, ["hello 1.2.0 OBD2-Logger", "live 5 soc_pct=73.4"])
        XCTAssertEqual(a.feed(Data("t x\r\n".utf8)), ["ok set x"])
    }

    func testLiveAndSummaries() {
        guard case .live(let r) = LoggerMessage.parse("live 5321000 soc_pct=73.4,power_kw=-4.905,duration_s=12i") else { return XCTFail() }
        XCTAssertEqual(r.deviceMs, 5321000)
        XCTAssertEqual(r["power_kw"], -4.905)
        XCTAssertEqual(r["duration_s"], 12)
        guard case .trip(let t) = LoggerMessage.parse("trip 0 distance_km=20,lat_start=48.01") else { return XCTFail() }
        XCTAssertEqual(t["lat_start"], 48.01)
    }

    func testStatus() {
        let line = #"status {"state":"quiet","vbat":13.1,"pending":false,"wifi":"","upload_s":-1,"uptime_s":5,"rounds":1,"fw":"1.2.0","heap":1,"pairing":true,"vehicle":"idbuzz"}"#
        guard case .status(let s) = LoggerMessage.parse(line) else { return XCTFail() }
        XCTAssertEqual(s.state, "quiet")
        XCTAssertTrue(s.pairing)
    }

    func testConfigLinesAndValidation() {
        XCTAssertEqual(LoggerMessage.parse("cfg wifi1_pass=a=b"), .cfg(key: "wifi1_pass", value: "a=b"))
        guard case .meta(let m) = LoggerMessage.parse("meta interval_s int 1 3600 0") else { return XCTFail() }
        XCTAssertNil(m.problem(with: "5"))
        XCTAssertNotNil(m.problem(with: "0"))
        XCTAssertNotNil(m.problem(with: "abc"))
    }

    func testOtaWindow() {
        var p = OtaPacer(image: Data(count: 20000), window: 8192)
        var sent = 0
        while let c = p.next(maxChunk: 180) { sent += c.count }
        XCTAssertEqual(sent, 8192)
        p.acknowledge(20000)
        while let c = p.next(maxChunk: 180) { sent += c.count }
        XCTAssertEqual(sent, 20000)
        XCTAssertTrue(p.done)
    }
}
