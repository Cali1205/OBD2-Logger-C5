// Decoder of the sniffer panel (main/sniff.html) against a hand-made capture.  node test/host/sniff_test.cjs
const fs = require('fs'), path = require('path'), assert = require('assert');
const html = fs.readFileSync(path.join(__dirname, '../../main/sniff.html'), 'utf8');
const js = /<script>([\s\S]*)<\/script>/.exec(html)[1];
const mod = {exports: {}};
new Function('module', js)(mod);
const {Dec} = mod.exports;

const capture = `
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
`;
const d = new Dec({});
for (const l of capture.split('\n')) d.line(l);
const tx = d.rows.filter(r => r.kind === 'tx');
const hex = a => a.map(b => b.toString(16).padStart(2, '0')).join('');

assert.strictEqual(d.clock.ms, Date.parse('2026-11-25T10:00:00Z'), '#clock note sets the wall clock');
assert.deepStrictEqual(d.rows.filter(r => r.kind === 'note').map(r => r.text), ['tippe jetzt Codierung'], '#clock is not a visible note');

const vin = tx[0];
assert.strictEqual(vin.text, 'ReadDID F190');
assert.strictEqual(String.fromCharCode(...vin.a.slice(3)), 'WV0ZZZ12345678901', 'multi-frame answer reassembled across the flow control frame');
assert.strictEqual(vin.rid, 0x17FE0076);

assert.strictEqual(tx.length, 6, 'malformed frame ignored, one row per request: ' + tx.map(r => r.text));
const [, gw1, clim, wr, gw2, tp] = tx;
assert.strictEqual(hex(clim.a), '7f2231', 'answer from 7B0 goes to the request on 746 although 710 was asked earlier');
assert.strictEqual(hex(gw1.a), '62f187313233', '11-bit pair 710/77A found without a rule');
assert.strictEqual(d.pair.get(0x77A), 0x710, 'pair learnt');
assert.strictEqual(wr.w, true, 'write is flagged');
assert.strictEqual(hex(wr.a), '6e0600', 'response pending waited out');
assert.strictEqual(Math.round((wr.rt - wr.t) * 1000), 1010);
assert.strictEqual(hex(gw2.a), '62f187313234');
assert.strictEqual(tp.text, 'TesterPresent 00');

const did = k => d.dids.get(k);
assert.strictEqual(did(0x710 + ':' + 0xF187).chg, 1, 'value change counted');
assert.strictEqual(did(0x710 + ':' + 0xF187).n, 2);
assert.strictEqual(did(0x17FC0076 + ':' + 0x0600).written, true, 'write lands in the DID table');
assert.strictEqual(hex(did(0x17FC0076 + ':' + 0x0600).val), '010203');
console.log('sniff decoder: all checks passed');
