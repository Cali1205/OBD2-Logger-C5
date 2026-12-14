// Pure track logic (no DOM): merges positions of an exported drive and interpolates them.
// A classic script, not an ES module: browsers refuse to load modules from file://.
(() => {
  const M_PER_DEG = 111320;
  const CAM_GAP = 3000;     // ms; longer CAM pauses are filled with the logger's GPS
  const GPS_MARGIN = 1000;  // ms; keeps GPS fill-ins away from CAM samples (two receivers, small offset)
  const MAX_CURVE = 30000;  // ms; beyond this only a straight line is honest
  const MAX_SPAN = 48 * 3600e3;  // ms; a longer "drive" means a bogus timestamp
  const MAX_LAT = 85.05;    // the map's mercator limit

  const lerp = (a, b, f) => a + (b - a) * f;
  const lerpAngle = (a, b, f) => (a + ((((b - a) % 360) + 540) % 360 - 180) * f + 360) % 360;

  /** Index of the first element with t > x. */
  function after(list, x, t = e => e) {
    let lo = 0, hi = list.length;
    while (lo < hi) {
      const mid = (lo + hi) >> 1;
      if (t(list[mid]) <= x) lo = mid + 1; else hi = mid;
    }
    return lo;
  }

  /** East/north offset in metres from a to b. */
  const offset = (a, b) => [
    (b.lon - a.lon) * M_PER_DEG * Math.cos(a.lat * Math.PI / 180),
    (b.lat - a.lat) * M_PER_DEG,
  ];

  /** The numeric samples of one column, by time. */
  function column(section, name) {
    const pairs = (section?.t ?? []).map((t, i) => [t, section[name]?.[i]])
      .filter(([t, v]) => Number.isFinite(t) && Number.isFinite(v))
      .sort((a, b) => a[0] - b[0]);
    return { t: pairs.map(p => p[0]), v: pairs.map(p => p[1]) };
  }

  /** Last value at or before x that is at most maxAge ms old, else null. */
  function latest(col, x, maxAge = Infinity) {
    const i = after(col.t, x) - 1;
    return i >= 0 && x - col.t[i] <= maxAge ? col.v[i] : null;
  }

  /** Valid positions by time, one per timestamp. */
  function positions(section, latName, lonName) {
    const out = [];
    (section?.t ?? []).forEach((t, i) => {
      const lat = section[latName]?.[i], lon = section[lonName]?.[i];
      const onMap = Number.isFinite(lat) && Number.isFinite(lon) && Math.abs(lat) <= MAX_LAT && Math.abs(lon) <= 180;
      if (Number.isFinite(t) && Math.abs(t) <= 8.64e15 && onMap && (lat || lon)) out.push({ t, lat, lon, i });  // 8.64e15: Date's range
    });
    return out.sort((a, b) => a.t - b.t).filter((p, i, all) => !i || p.t > all[i - 1].t);
  }

  /**
   * CAM times are the logger's reception times and jitter by several 100 ms, which makes the car surge.
   * While moving, distance / speed says how far apart two samples really are; shift the times to agree,
   * keeping the local average so the drive stays on the clock. Positions are never changed.
   */
  function retime(cam) {
    let start = 0;
    for (let end = 1; end <= cam.length; end++) {
      if (end < cam.length && cam[end].t - cam[end - 1].t <= CAM_GAP) continue;
      const run = cam.slice(start, end);
      start = end;
      let clock = run[0].t;
      const clocks = run.map((p, i) => {
        if (i) {
          const q = run[i - 1];
          const v = Number.isFinite(q.speed) && Number.isFinite(p.speed) ? (q.speed + p.speed) / 7.2 : 0;  // mean, m/s
          clock += v > 3 ? Math.hypot(...offset(q, p)) / v * 1000 : p.t - q.t;
        }
        return clock;
      });
      const shifts = run.map((_, i) => {
        const from = Math.max(0, i - 5), to = Math.min(run.length, i + 6);
        let lag = 0;
        for (let k = from; k < to; k++) lag += run[k].t - clocks[k];
        const shift = clocks[i] + lag / (to - from) - run[i].t;
        return Math.sign(shift) * Math.min(800, Math.max(0, Math.abs(shift) - 50));  // leave good times alone
      });
      run.forEach((p, i) => { p.t = Math.max(p.t + shifts[i], i ? run[i - 1].t + 50 : -Infinity); });
    }
    return cam;
  }

  const num = v => Number.isFinite(v) ? v : null;

  function merge(doc) {
    const cam = retime(positions(doc.cam, 'lat', 'lon').map(p => ({
      ...p, src: 'cam',
      heading: num(doc.cam.heading_deg?.[p.i]),
      speed: num(doc.cam.speed_kmh?.[p.i]),
      reverse: !!doc.cam.reverse?.[p.i],
    })));
    const gps = positions(doc.signals, 'gps_lat', 'gps_lon').filter(g => {
      const j = after(cam, g.t, p => p.t);
      const prev = cam[j - 1]?.t ?? -Infinity, next = cam[j]?.t ?? Infinity;
      return next - prev > CAM_GAP && g.t - prev >= GPS_MARGIN && next - g.t >= GPS_MARGIN;
    }).map(p => ({ ...p, src: 'gps', heading: null, speed: null, reverse: false }));
    return [...cam, ...gps].sort((a, b) => a.t - b.t);  // timestamps stay unique: GPS keeps its margin to CAM
  }

  /** Velocity (m/s east, north) from a point's own speed and heading, before headings are filled in. */
  function velocity(p) {
    if (p.speed == null || p.heading == null) return null;
    const v = p.speed / 3.6 * (p.reverse ? -1 : 1), h = p.heading * Math.PI / 180;
    return [v * Math.sin(h), v * Math.cos(h)];
  }

  /** Points without a heading get the direction of travel, or keep the previous one while standing. */
  function fillHeadings(pts) {
    const bearing = (a, b) => {
      if (!a || !b) return null;
      const [x, y] = offset(a, b);
      return Math.hypot(x, y) > 5 ? (Math.atan2(x, y) * 180 / Math.PI + 360) % 360 : null;
    };
    let last = null;
    pts.forEach((p, i) => {
      p.heading ??= bearing(p, pts[i + 1]) ?? bearing(pts[i - 1], p) ?? last;
      last = p.heading;
    });
    const first = pts.find(p => p.heading != null)?.heading ?? 0;
    for (const p of pts) p.heading ??= first;
  }

  /** Cubic Hermite between two points; a straight line when a velocity is missing or the gap is long. */
  function between(a, b, t) {
    const span = b.t - a.t, s = (t - a.t) / span;
    const heading = lerpAngle(a.heading, b.heading, s);
    if (!a.v || !b.v || span > MAX_CURVE) return { lat: lerp(a.lat, b.lat, s), lon: lerp(a.lon, b.lon, s), heading };
    const d = offset(a, b), limit = 3 * Math.hypot(...d);  // longer tangents make the curve loop
    const tangent = v => {
      const len = Math.hypot(...v) * span / 1000;
      const k = span / 1000 * (len > limit ? limit / len : 1);
      return [v[0] * k, v[1] * k];
    };
    const m0 = tangent(a.v), m1 = tangent(b.v);
    const h10 = s * s * s - 2 * s * s + s, h01 = -2 * s * s * s + 3 * s * s, h11 = s * s * s - s * s;
    const [x, y] = [0, 1].map(k => h10 * m0[k] + h01 * d[k] + h11 * m1[k]);
    return {
      lat: a.lat + y / M_PER_DEG,
      lon: a.lon + x / (M_PER_DEG * Math.cos(a.lat * Math.PI / 180)),
      heading,
    };
  }

  /**
   * Times at which to draw the trail: the points, plus steps between neighbours close enough to curve.
   * Entries are at least `step` apart (except the last), and `step` grows so there are at most about `max`.
   */
  function sampleTimes(points, step, max) {
    if (!points.length) return [];
    step = Math.max(step, (points.at(-1).t - points[0].t) / max);
    const out = [points[0].t];
    for (let i = 1; i < points.length; i++) {
      const a = points[i - 1].t, b = points[i].t;
      if (b - a <= MAX_CURVE) for (let t = a + step; t < b; t += step) out.push(t);
      if (b - out.at(-1) >= step || i === points.length - 1) out.push(b);
    }
    return out;
  }

  function build(doc) {
    const points = merge(doc);
    if (points.length && points.at(-1).t - points[0].t > MAX_SPAN) {
      throw new Error('the positions span more than 48 h (bad timestamp?)');
    }
    for (const p of points) p.v = velocity(p);
    fillHeadings(points);
    const cache = new Map();
    const value = (section, name, t, maxAge) => {
      const key = section + '.' + name;
      if (!cache.has(key)) cache.set(key, column(doc[section], name));
      return latest(cache.get(key), t, maxAge);
    };
    return {
      points,
      t0: points[0]?.t,
      t1: points.at(-1)?.t,
      value,
      sampleTimes: (step = 500, max = 100000) => sampleTimes(points, step, max),
      speed: t => value('cam', 'speed_kmh', t, 3000) ?? value('signals', 'speed_kmh', t, 12000),
      power: t => value('signals', 'power_kw', t, 12000),
      /** Position and heading at time t, held at the ends; null without any position. */
      at(t) {
        if (!points.length) return null;
        const i = after(points, t, p => p.t);
        const a = points[i - 1], b = points[i];
        if (a && b) return between(a, b, t);
        const p = a ?? b;
        return { lat: p.lat, lon: p.lon, heading: p.heading };
      },
    };
  }

  globalThis.Track = { build, lerpAngle, column, latest, after };
})();
