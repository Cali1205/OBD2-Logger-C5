// node test_track.mjs  -- synthetic coordinates near 0/0 only.
import './track.js';
const { build, lerpAngle, column, latest } = globalThis.Track;

let passed = 0, failed = 0;
function check(name, ok) {
  if (ok) passed++; else { failed++; console.log('FAIL', name); }
}
const near = (a, b, eps = 1e-9) => Math.abs(a - b) <= eps;
const M = 1 / 111320;  // one metre in degrees near the equator

// A drive north, then turning east: 10 m/s, one sample per second.
const curve = {
  cam: {
    t: [1000, 2000, 3000],
    lat: [1, 1 + 10 * M, 1 + 17 * M],
    lon: [1, 1, 1 + 7 * M],
    heading_deg: [0, 0, 90],
    speed_kmh: [36, 36, 36],
  },
};
const tr = build(curve);
curve.cam.t.forEach((t, i) => {
  const p = tr.at(t);
  check(`sample ${i} position`, near(p.lat, curve.cam.lat[i]) && near(p.lon, curve.cam.lon[i]));
  check(`sample ${i} heading`, near(p.heading, curve.cam.heading_deg[i]));
});
const mid = tr.at(1500);
check('midpoint between neighbours', mid.lat > 1 && mid.lat < 1 + 10 * M && near(mid.lon, 1));
check('straight midpoint is the middle', near(mid.lat, 1 + 5 * M, 0.2 * M));
const bend = tr.at(2500);
check('curve bulges toward the old heading', bend.lat > 1 + 13.5 * M && bend.lon < 1 + 3.5 * M);
check('held before start and after end', near(tr.at(0).lat, 1) && near(tr.at(99999).lon, 1 + 7 * M));

check('350 -> 10 passes 0', near(lerpAngle(350, 10, 0.5), 0) && near(lerpAngle(350, 10, 0.25), 355));
check('10 -> 350 passes 0', near(lerpAngle(10, 350, 0.75), 355));
const north = build({ cam: { t: [0, 1000], lat: [1, 1 + 10 * M], lon: [1, 1], heading_deg: [350, 10], speed_kmh: [36, 36] } });
check('track heading through 0', near(north.at(500).heading, 0));

// Missing speed or heading: straight line.
const bare = build({ cam: { t: [0, 1000], lat: [1, 1 + 10 * M], lon: [1, 1 + 20 * M] } });
check('no speed/heading is linear', near(bare.at(250).lat, 1 + 2.5 * M) && near(bare.at(250).lon, 1 + 5 * M));
check('heading derived from travel', near(bare.at(500).heading, 63.4, 0.1));

// Gap > 30 s: straight line although speed and heading would bend it.
const long = build({ cam: { t: [0, 40000], lat: [1, 1 + 100 * M], lon: [1, 1 + 100 * M], heading_deg: [0, 90], speed_kmh: [36, 36] } });
check('long gap is linear', near(long.at(10000).lat, 1 + 25 * M) && near(long.at(10000).lon, 1 + 25 * M));

// Standing still must not move, whatever the speed says.
const still = build({ cam: { t: [0, 5000], lat: [1, 1], lon: [1, 1], heading_deg: [90, 90], speed_kmh: [50, 50] } });
check('no loop without movement', near(still.at(2500).lat, 1) && near(still.at(2500).lon, 1));

// Jittery reception times: 20 m/s, one sample per second, logged up to 0.4 s early or late.
const jitter = [0, 400, -300, 200, -400, 300, 0, -200, 400, 0];
const shaky = build({ cam: {
  t: jitter.map((j, i) => i * 1000 + j),
  lat: jitter.map((_, i) => 1 + i * 20 * M), lon: jitter.map(() => 1),
  heading_deg: jitter.map(() => 0), speed_kmh: jitter.map(() => 72),
} });
const steps = shaky.points.slice(1).map((p, i) => (p.t - shaky.points[i].t) / 1000);
check('jitter evened out', steps.every(s => s > 0.85 && s < 1.15));
check('positions unchanged', shaky.points.every((p, i) => p.lat === 1 + i * 20 * M));

// Signals GPS: only inside CAM pauses (> 3 s) and before/after CAM.
const fill = build({
  cam: { t: [10000, 11000, 31000, 32000], lat: [1, 1, 1, 1], lon: [1, 1 + 10 * M, 1 + 210 * M, 1 + 220 * M] },
  signals: {
    t: [0, 10500, 16000, 21000, 26000, 30500, 40000],
    gps_lat: [1, 2, 1 + 50 * M, null, 1 + 50 * M, 2, 1],
    gps_lon: [1 - 50 * M, 1, 1 + 60 * M, null, 1 + 160 * M, 1, 1 + 300 * M],
    speed_kmh: [0, 1, 2, 3, 4, 5, 6],
  },
});
check('gps fill-in picks', fill.points.filter(p => p.src === 'gps').map(p => p.t).join() === '0,16000,26000,40000');
check('gps used in the gap', near(fill.at(16000).lat, 1 + 50 * M) && near(fill.at(16000).lon, 1 + 60 * M));
check('time range includes gps', fill.t0 === 0 && fill.t1 === 40000);

const gpsOnly = build({ signals: { t: [0, 5000], gps_lat: [1, 1 + 10 * M], gps_lon: [1, 1] } });
check('gps only drive', near(gpsOnly.at(2500).lat, 1 + 5 * M) && near(gpsOnly.at(2500).heading, 0));
check('empty document', build({}).points.length === 0);

// Held values.
const col = column({ t: [0, 1000, 2000], a: [5, null, 7] }, 'a');
check('nulls skipped', latest(col, 1500) === 5 && latest(col, 2000) === 7 && latest(col, -1) === null);
check('max age', latest(col, 1500, 1000) === null);
check('missing column', latest(column({ t: [0] }, 'x'), 5) === null && latest(column(undefined, 'x'), 5) === null);
check('speed falls back to signals', fill.speed(16000) === 2);

const attempt = f => { try { return f(); } catch (e) { return e; } };
const times = t => t.points.map(p => p.t).join();
const finite = p => [p.lat, p.lon, p.heading].every(Number.isFinite);

// Unknown speed or heading.
const even = [0, 1000, 2000, 3000, 4000, 5000, 6000, 7000];
const northward = extra => build({ cam: { t: even, lat: even.map((_, i) => 1 + i * 20 * M), lon: even.map(() => 1), ...extra } });
const partial = northward({ speed_kmh: even.map((_, i) => i % 2 ? null : 72), heading_deg: even.map((_, i) => i % 2 ? 0 : null) });
check('partly unknown speed keeps the times', times(partial) === even.join());
check('partly unknown speed and heading interpolate', finite(partial.at(1500)) && near(partial.at(1500).lat, 1 + 30 * M) && near(partial.at(1500).heading, 0));
const blank = northward({ speed_kmh: even.map(() => null), heading_deg: even.map(() => null) });
check('unknown speed keeps the times', times(blank) === even.join() && finite(blank.at(1500)) && blank.speed(1500) === null);

// Unsorted and duplicate times.
const mixed = column({ t: [2000, 0, 1000], a: [3, 1, 2] }, 'a');
check('unsorted column', latest(mixed, 500) === 1 && latest(mixed, 1500) === 2 && latest(mixed, 2500) === 3);
const twice = build({ cam: {
  t: [2000, 0, 1000, 1000], lat: [1 + 40 * M, 1, 1 + 20 * M, 1 + 20 * M], lon: [1, 1, 1, 1], speed_kmh: [72, 72, 72, 72],
} });
check('duplicate and unsorted cam times', times(twice) === '0,1000,2000');

// Single sample and no sample.
const one = build({ cam: { t: [5000], lat: [1], lon: [1] } });
check('single sample', one.t0 === 5000 && one.t1 === 5000 && near(one.at(0).lat, 1) && near(one.at(9999).lat, 1) && finite(one.at(5000)));
check('single sample trail', attempt(() => one.sampleTimes().join()) === '5000');
check('empty track has no position', attempt(() => build({}).at(0)) === null);
check('empty track has no trail', attempt(() => build({}).sampleTimes().length) === 0);

// Reverse gear: facing north, moving south, no loop.
const back = build({ cam: { t: [0, 1000], lat: [1, 1 - 10 * M], lon: [1, 1], heading_deg: [0, 0], speed_kmh: [36, 36], reverse: [true, true] } });
check('reverse is straight', near(back.at(250).lat, 1 - 2.5 * M, 0.2 * M) && near(back.at(250).heading, 0));

// Values that are not numbers, positions that are not on the map.
const junk = build({
  cam: { t: [0, 1000, 2000], lat: [1, 1 + 10 * M, '1'], lon: [1, 1, 1], heading_deg: ['N', 0, 0], speed_kmh: ['fast', 36, 36] },
  signals: { t: [0, 1000], power_kw: [5, 'x'] },
});
check('non-numeric position dropped', times(junk) === '0,1000');
check('non-numeric heading and speed ignored', finite(junk.at(500)) && junk.speed(500) === null);
check('non-numeric value skipped', junk.power(1500) === 5);
const off = build({ cam: { t: [0, 1000, 2000, 3000], lat: [1, 95, 1 + 10 * M, 1], lon: [1, 1, 1, 181] } });
check('out of range positions dropped', times(off) === '0,2000');
check('impossible time dropped', times(build({ cam: { t: [0, 1e300], lat: [1, 1], lon: [1, 1] } })) === '0');
const bogus = attempt(() => build({ cam: { t: [0, 1.8e12], lat: [1, 1], lon: [1, 1] } }));
check('absurd time span rejected', /48 h/.test(bogus.message));

// Trail sampling.
const gap = build({ cam: { t: [0, 1000, 3601000], lat: [1, 1 + 10 * M, 1 + 20 * M], lon: [1, 1, 1] } });
check('a long gap has only its ends', attempt(() => gap.sampleTimes(500).join()) === '0,500,1000,3601000');
const dense = Array.from({ length: 1000 }, (_, i) => i * 20000);
const many = build({ cam: { t: dense, lat: dense.map((_, i) => 1 + i * M), lon: dense.map(() => 1) } });
const sampled = attempt(() => many.sampleTimes(500, 100));
check('samples are capped', sampled.length <= 102 && sampled.at(-1) === many.t1);

console.log(`${passed} passed, ${failed} failed`);
process.exitCode = failed ? 1 : 0;
