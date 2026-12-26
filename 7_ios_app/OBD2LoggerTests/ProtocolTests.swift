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
        let line = #"status {"state":"quiet","vbat":13.1,"pending":false,"wifi":"","upload_s":-1,"uptime_s":5,"rounds":1,"fw":"1.2.0","heap":1,"pairing":true,"vehicle":"idbuzz","trip_s":125,"charge_s":-1}"#
        guard case .status(let s) = LoggerMessage.parse(line) else { return XCTFail() }
        XCTAssertEqual(s.state, "quiet")
        XCTAssertTrue(s.pairing)
        XCTAssertEqual(s.trip_s, 125)
        XCTAssertEqual(s.charge_s, -1)
    }

    func testConfigLinesAndValidation() {
        XCTAssertEqual(LoggerMessage.parse("cfg wifi1_pass=a=b"), .cfg(key: "wifi1_pass", value: "a=b"))
        guard case .meta(let m) = LoggerMessage.parse("meta interval_s int 1 3600 0") else { return XCTFail() }
        XCTAssertNil(m.problem(with: "5"))
        XCTAssertNotNil(m.problem(with: "0"))
        XCTAssertNotNil(m.problem(with: "abc"))
    }

    func testWifiSearchLines() {
        XCTAssertEqual(LoggerMessage.parse("wifi -61 149 wpa2/3 Anna’s iPhone"),
                       .wifi(WifiNetwork(ssid: "Anna’s iPhone", rssi: -61, channel: 149, security: "wpa2/3")))
        XCTAssertEqual(LoggerMessage.parse("wifi-end 3"), .wifiEnd)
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

    func testGitHubReleaseParsing() {
        let json = #"{"name":"1.2.0+def5678","published_at":"2026-11-30T09:20:00Z","assets":[{"name":"notes.txt","browser_download_url":"https://github.com/d/1"},{"name":"obd2logger.bin","browser_download_url":"https://github.com/d/2"}]}"#
        let r = GitHubFirmware.parse(Data(json.utf8))
        XCTAssertEqual(r?.version, "1.2.0+def5678")
        XCTAssertEqual(r?.asset.absoluteString, "https://github.com/d/2")
        XCTAssertNotNil(r?.published)
        XCTAssertEqual(r?.test, false)
        let beta = GitHubFirmware.parse(Data(json.replacingOccurrences(of: "11-30", with: "12-26").replacingOccurrences(of: #"{"name":"1.2.0"#, with: #"{"prerelease":true,"name":"1.3.1"#).utf8))
        XCTAssertEqual(beta?.test, true)
        XCTAssertEqual(GitHubFirmware.newest(r!, beta!), beta)
        XCTAssertEqual(GitHubFirmware.newest(beta!, r!), beta)
        XCTAssertNil(GitHubFirmware.parse(Data(#"{"name":"x","assets":[]}"#.utf8)))
    }

    func testSnifferReassemblesAndPairs() {
        var d = SniffDecoder()
        for l in ["c 10.100000 17FC0076#0322F19055555555", "c 10.110000 17FE0076#101462F190575630",
                  "c 10.111000 17FC0076#300000AAAAAAAAAA", "c 10.112000 17FE0076#215A5A5A31323334",
                  "c 10.113000 17FE0076#2235363738393031", "c 10.300000 710#0322F18755555555", "c 10.320000 77A#0662F18731323355"] {
            guard let f = SniffFrame.parse(logger: l) else { return XCTFail(l) }
            d.frame(f)
        }
        XCTAssertEqual(d.rows.count, 2)
        XCTAssertEqual(d.rows[0].text, "ReadDID F190")
        XCTAssertEqual(UDS.ascii(d.rows[0].shownAnswer ?? []), "WV0ZZZ12345678901")
        XCTAssertEqual(d.pair[0x77A], 0x710)
        XCTAssertEqual(d.dids["\(0x710):\(0xF187)"]?.val, [0x31, 0x32, 0x33])
    }
}
