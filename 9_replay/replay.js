// Drive replay viewer. Needs maplibregl, deck and Track as globals (see index.html).
(() => {
  const { MapboxOverlay, PathLayer, SimpleMeshLayer, DataFilterExtension } = deck;
  const { build, lerpAngle, after } = Track;
  const $ = id => document.getElementById(id);

  const DEM_URL = 'https://s3.amazonaws.com/elevation-tiles-prod/terrarium/{z}/{x}/{y}.png';
  const DEM_ZOOM = 13;       // same ceiling for the map's terrain and our heights, so both agree
  const TRAIL_STEP = 500;    // ms between trail vertices
  const TRAIL_LIFT = 0.8;    // m above ground
  const NO_PADDING = { top: 0, bottom: 0, left: 0, right: 0 };
  const driven = new DataFilterExtension({ filterSize: 1 });  // hides the not-yet-driven trail on the GPU

  // ---------- map ----------
  const map = new maplibregl.Map({
    container: 'map', style: 'https://tiles.openfreemap.org/styles/liberty',
    center: [10, 50], zoom: 3.5, maxPitch: 75,
  });
  map.on('load', () => {
    map.addSource('dem', {
      type: 'raster-dem', tiles: [DEM_URL], encoding: 'terrarium', tileSize: 256, maxzoom: DEM_ZOOM,
      attribution: '<a href="https://registry.opendata.aws/terrain-tiles/">Terrain Tiles</a>',
    });
    map.setTerrain({ source: 'dem' });
    // the liberty style already extrudes its building layer ("building-3d", zoom 14+)
  });
  // Overlaid (not interleaved): the car and trail stay visible behind hills and buildings.
  const overlay = new MapboxOverlay({ layers: [] });
  map.addControl(overlay);

  /** Height lookup from the terrarium tiles under the given [lon, lat] points. */
  async function loadElevation(points) {
    const n = 2 ** DEM_ZOOM;
    const tileXY = (lon, lat) => [
      (lon + 180) / 360 * n,
      (1 - Math.asinh(Math.tan(lat * Math.PI / 180)) / Math.PI) / 2 * n,
    ];
    const keys = new Set(points.map(p => tileXY(...p).map(Math.floor).join('/')));
    const tiles = new Map();
    await Promise.all([...keys].map(key => new Promise(done => {
      const img = new Image();
      img.crossOrigin = 'anonymous';
      img.onload = () => {
        const ctx = Object.assign(document.createElement('canvas'), { width: 256, height: 256 })
          .getContext('2d', { willReadFrequently: true });
        ctx.drawImage(img, 0, 0);
        tiles.set(key, ctx.getImageData(0, 0, 256, 256).data);
        done();
      };
      img.onerror = done;  // that tile stays at height 0
      img.src = DEM_URL.replace('{z}/{x}/{y}', `${DEM_ZOOM}/${key}`);
    })));

    return (lon, lat) => {
      const [x, y] = tileXY(lon, lat);
      const data = tiles.get(`${Math.floor(x)}/${Math.floor(y)}`);
      if (!data) return 0;
      const clamp = v => Math.min(255, Math.max(0, v));
      const px = clamp((x % 1) * 256 - 0.5), py = clamp((y % 1) * 256 - 0.5);
      const at = (i, j) => {
        const o = (j * 256 + i) * 4;
        return data[o] * 256 + data[o + 1] + data[o + 2] / 256 - 32768;
      };
      const i = Math.floor(px), j = Math.floor(py), i1 = clamp(i + 1), j1 = clamp(j + 1);
      const top = at(i, j) + (at(i1, j) - at(i, j)) * (px - i);
      const bottom = at(i, j1) + (at(i1, j1) - at(i, j1)) * (px - i);
      return top + (bottom - top) * (py - j);
    };
  }

  // ---------- car mesh (metres, front = +y, up = +z) ----------
  /** A box whose top face may span a different y range (sloped front or back). */
  function box(x0, x1, y0, y1, z0, z1, ty0 = y0, ty1 = y1) {
    const c = [[x0, y0, z0], [x1, y0, z0], [x1, y1, z0], [x0, y1, z0], [x0, ty0, z1], [x1, ty0, z1], [x1, ty1, z1], [x0, ty1, z1]];
    return [[0, 3, 2, 1], [4, 5, 6, 7], [0, 1, 5, 4], [2, 3, 7, 6], [1, 2, 6, 5], [3, 0, 4, 7]]
      .map(face => face.map(i => c[i]));
  }
  function mesh(...boxes) {
    const positions = [], normals = [];
    for (const [a, b, c, d] of boxes.flat()) {
      const u = [0, 1, 2].map(i => c[i] - a[i]), v = [0, 1, 2].map(i => d[i] - b[i]);
      const n = [u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]];
      const len = Math.hypot(...n);
      for (const p of [a, b, c, a, c, d]) {
        positions.push(...p);
        normals.push(...n.map(k => k / len));
      }
    }
    return {
      positions: { value: new Float32Array(positions), size: 3 },
      normals: { value: new Float32Array(normals), size: 3 },
    };
  }
  const both = (x0, x1, ...rest) => [box(x0, x1, ...rest), box(-x1, -x0, ...rest)];
  const corners = x => [box(x, x + 0.14, 2.28, 2.38, 0.75, 1.0), box(x, x + 0.14, -2.38, -2.28, 0.75, 1.0)];

  const has = (bits, mask) => !!(bits & mask);
  // [name, mesh, color(state), lamp]
  const CAR_PARTS = [
    ['body', mesh(box(-1, 1, -2.35, 2.35, 0.35, 1.15, -2.35, 2.2)), () => [0, 130, 150]],
    ['cabin', mesh(box(-0.97, 0.97, -2.3, 1.75, 1.15, 1.9, -2.2, 1.05)), () => [235, 238, 242]],
    ['glass', mesh(box(-0.99, 0.99, -2.31, 1.69, 1.24, 1.72, -2.25, 1.24)), () => [45, 65, 90]],
    ['wheels', mesh(...both(0.82, 1.05, 1.1, 1.85, 0, 0.72), ...both(0.82, 1.05, -1.85, -1.1, 0, 0.72)), () => [30, 30, 34]],
    ['head', mesh(...both(0.35, 0.8, 2.3, 2.39, 0.72, 0.92)),
      s => has(s.lights, 64) ? [190, 220, 255] : has(s.lights, 128 | 8) ? [255, 245, 180] : [120, 120, 120], true],
    ['tail', mesh(...both(0.45, 0.8, -2.39, -2.3, 0.8, 1.05)), s => s.brake ? [255, 20, 20] : [110, 25, 25], true],
    ['left', mesh(...corners(-0.98)), s => s.blink && has(s.lights, 32) ? [255, 170, 0] : [130, 100, 50], true],
    ['right', mesh(...corners(0.84)), s => s.blink && has(s.lights, 16) ? [255, 170, 0] : [130, 100, 50], true],
  ];

  // ---------- colors ----------
  const SCALES = {
    speed: [[0, [110, 80, 230]], [30, [0, 170, 255]], [50, [0, 190, 90]], [80, [245, 195, 0]], [110, [255, 110, 0]], [140, [215, 0, 60]]],
    power: [[-50, [0, 80, 255]], [-10, [0, 180, 150]], [0, [150, 150, 150]], [15, [245, 195, 0]], [40, [255, 110, 0]], [80, [215, 0, 60]]],
  };
  function colorFor(scale, v) {
    if (v == null) return [130, 130, 130];
    const i = after(scale, v, s => s[0]);
    const [a, b] = [scale[Math.max(0, i - 1)], scale[Math.min(scale.length - 1, i)]];
    const f = a === b ? 0 : (v - a[0]) / (b[0] - a[0]);
    return a[1].map((c, k) => Math.round(c + (b[1][k] - c) * f));
  }

  // ---------- state ----------
  let drive = null;   // { doc, track, height, segments, full }
  let now = 0, playing = false, rate = 1, colorMode = 'speed';
  let camera = 'chase', bearing = 0, snap = true, pointerDown = false, dirty = true;
  const zoom = { chase: 19, top: 16.5 };

  const position = t => {
    const p = drive.track.at(t);
    return { ...p, pos: [p.lon, p.lat, drive.height(p.lon, p.lat) + TRAIL_LIFT] };
  };

  function colorize() {
    const read = drive.track[colorMode];
    drive.segments = drive.segments.map(s => ({ ...s, color: colorFor(SCALES[colorMode], read(s.t)) }));
    const scale = SCALES[colorMode], lo = scale[0][0], hi = scale.at(-1)[0];
    $('legend').querySelector('i').style.background =
      `linear-gradient(90deg, ${scale.map(([v, c]) => `rgb(${c}) ${(v - lo) / (hi - lo) * 100}%`)})`;
    $('legend-min').textContent = lo;
    $('legend-max').textContent = `${hi} ${colorMode === 'speed' ? 'km/h' : 'kW'}`;
    dirty = true;
  }

  // ---------- loading ----------
  let loads = 0;
  async function load(text) {
    const id = ++loads;
    try {
      const doc = JSON.parse(text);
      if (doc?.version !== 1) throw new Error('not a version 1 trip export');
      const track = build(doc);
      if (!(track.t1 > track.t0)) throw new Error('the file holds no usable positions');
      $('status').textContent = 'Loading terrain…';

      const samples = track.sampleTimes(TRAIL_STEP).map(t => ({ t, ...track.at(t) }));
      const height = await loadElevation(samples.map(p => [p.lon, p.lat]));
      if (id !== loads) return;  // a newer file was opened meanwhile

      const segments = [];
      let last = samples[0];
      for (const p of samples) {
        // standing still adds no vertex (0.000004 degrees is about 0.4 m)
        if (Math.abs(p.lat - last.lat) + Math.abs(p.lon - last.lon) < 4e-6) continue;
        const vertex = q => [q.lon, q.lat, height(q.lon, q.lat) + TRAIL_LIFT];
        segments.push({ t: p.t, path: [vertex(last), vertex(p)] });
        last = p;
      }
      const full = segments.length ? [segments[0].path[0], ...segments.map(s => s.path[1])] : [];
      drive = { doc, track, height, segments, full: full.length ? [{ path: full }] : [] };

      now = track.t0;
      setPlaying(false);
      $('drop').hidden = true;
      $('hud').hidden = $('controls').hidden = false;
      $('status').textContent = '';
      showTrip(doc.trip);
      colorize();
      drawChart();
      $('timeline').setAttribute('aria-valuemax', Math.round((track.t1 - track.t0) / 1000));
      setCamera('chase');
    } catch (e) {
      if (id !== loads) return;
      $('drop').hidden = false;
      $('status').textContent = 'Could not load: ' + e.message;
    }
  }

  const openFile = file => file?.text().then(load, e => { $('drop').hidden = false; $('status').textContent = 'Could not read: ' + e.message; });
  for (const id of ['file', 'file2']) $(id).onchange = e => { openFile(e.target.files[0]); e.target.value = ''; };
  addEventListener('dragover', e => e.preventDefault());
  addEventListener('drop', e => { e.preventDefault(); openFile(e.dataTransfer.files[0]); });
  const src = new URLSearchParams(location.search).get('src');
  if (src) {
    fetch(src)
      .then(r => { if (!r.ok) throw new Error('HTTP ' + r.status); return r.text(); })
      .then(load, e => { $('status').textContent = `Could not fetch ${src}: ${e.message}`; });
  }

  // ---------- HUD ----------
  const fmt = (v, digits, unit = '') => Number.isFinite(v) ? v.toFixed(digits) + unit : '–';

  function list(element, rows) {
    element.replaceChildren(...rows.flatMap(([name, value]) => {
      const dt = document.createElement('dt'), dd = document.createElement('dd');
      dt.textContent = name;
      dd.textContent = value;
      return [dt, dd];
    }));
  }

  function showTrip(trip) {
    list($('trip'), !trip ? [] : [
      ['Distance', fmt(trip.distance_km, 1, ' km')],
      ['Duration', fmt(Number.isFinite(trip.duration_s) ? trip.duration_s / 60 : null, 0, ' min')],
      ['Consumption', fmt(trip.kwh_per_100km, 1, ' kWh/100km')],
      ['SoC', `${fmt(trip.soc_start, 0, ' %')} → ${fmt(trip.soc_end, 0, ' %')}`],
    ]);
  }

  // [bit mask, label, class]
  const LIGHTS = [[32, '◀ left', 'amber'], [16, 'right ▶', 'amber'], [128, 'low beam', 'green'], [64, 'high beam', 'blue'],
    [8, 'DRL', 'green'], [2, 'fog', 'amber'], [1, 'parking', 'green'], [4, 'reversing', '']];
  const ASSISTS = [[64, 'brake', 'red'], [32, 'accelerator', ''], [4, 'ACC', 'green'], [2, 'cruise', 'green'],
    [1, 'limiter', 'green'], [16, 'emergency brake', 'red'], [8, 'collision warning', 'red']];

  function carState() {
    const cam = (name, maxAge) => drive.track.value('cam', name, now, maxAge);
    return { cam, lights: cam('lights', 5000) ?? 0, assist: cam('accel_ctl', 3000) ?? 0 };
  }

  function updateHud({ cam, lights, assist }) {
    const sig = (name, maxAge) => drive.track.value('signals', name, now, maxAge);
    $('clock').textContent = new Date(now).toLocaleTimeString('en-GB');
    $('speed-value').textContent = fmt(drive.track.speed(now), 0);
    list($('values'), [
      ['Power', fmt(drive.track.power(now), 1, ' kW')],
      ['SoC', fmt(sig('soc_pct', 60000), 1, ' %')],
      ['Range', fmt(sig('range_km'), 0, ' km')],
      ['Outside', fmt(sig('outside_temp_c'), 1, ' °C')],
      ['Steering', fmt(cam('steer_deg', 3000), 0, '°')],
      ['Accel long', fmt(cam('acc_long', 3000), 1, ' m/s²')],
      ['Accel lat', fmt(cam('acc_lat', 3000), 1, ' m/s²')],
    ]);
    const badges = [...LIGHTS.filter(l => lights & l[0]), ...ASSISTS.filter(a => assist & a[0])];
    $('badges').replaceChildren(...badges.map(([, text, cls]) => Object.assign(document.createElement('span'), { textContent: text, className: cls })));
  }

  // ---------- rendering ----------
  function updateLayers(car, state) {
    const k = after(drive.segments, now, s => s.t);
    const next = drive.segments[k];
    const tip = next ? [{ path: [next.path[0], car.pos], color: next.color }] : [];
    const trail = (id, data, width, getColor, more) => new PathLayer({
      id, data, getPath: d => d.path, getColor, getWidth: width, widthUnits: 'pixels', capRounded: true, jointRounded: true, ...more,
    });

    const scale = Math.max(1, 2 ** (18 - map.getZoom()));  // keep the car visible when zoomed out
    const flags = { lights: state.lights, brake: has(state.assist, 64), blink: (performance.now() * 1.5 / 1000) % 1 < 0.5 };
    const data = [{ position: [car.pos[0], car.pos[1], car.pos[2] - TRAIL_LIFT], yaw: -car.heading }];

    overlay.setProps({
      layers: [
        trail('all', drive.full, 5, () => [60, 70, 90, 170]),
        // same data every frame (no re-upload), only the range moves; times relative to t0 fit a float32
        trail('driven', drive.segments, 7, d => d.color, {
          extensions: [driven], getFilterValue: d => d.t - drive.track.t0, filterRange: [0, now - drive.track.t0],
        }),
        trail('tip', tip, 7, d => d.color),
        ...CAR_PARTS.map(([id, geometry, color, lamp]) => new SimpleMeshLayer({
          id, data, mesh: geometry, sizeScale: scale,
          getPosition: d => d.position, getOrientation: d => [0, d.yaw, 0], getColor: color(flags),
          // lamps: full ambient and nothing else, so they keep their color (material: false still shades them)
          material: lamp ? { ambient: 1, diffuse: 0, specularColor: [0, 0, 0] } : { ambient: 0.55, diffuse: 0.6, shininess: 32 },
        })),
      ],
    });
  }

  // ---------- camera ----------
  function setCamera(mode) {
    camera = mode;
    snap = dirty = true;
    map.scrollZoom[mode === 'free' ? 'enable' : 'disable']();  // follow modes zoom via the wheel handler below
    pressed('camera', mode);
    unpad();
  }

  // The free camera turns around the screen centre, so drop the chase padding - but not mid-gesture:
  // a jumpTo would cancel it. 'moveend' catches up after a drag.
  function unpad() {
    if (camera === 'free' && !pointerDown && map.getPadding().top) map.jumpTo({ padding: NO_PADDING });
  }

  function follow(car, seconds) {
    if (camera === 'free' || pointerDown) return;
    const chase = camera === 'chase';
    const target = chase ? car.heading : 0;
    bearing = snap ? target : lerpAngle(bearing, target, 1 - Math.exp(-seconds / 0.5));
    snap = false;
    map.jumpTo({
      center: [car.lon, car.lat], zoom: zoom[camera], bearing, pitch: chase ? 60 : 0,
      padding: { ...NO_PADDING, top: chase ? map.getContainer().clientHeight * 0.3 : 0 },
    });
  }

  map.getCanvasContainer().addEventListener('wheel', e => {
    if (camera === 'free') return;
    e.preventDefault();
    zoom[camera] = Math.min(20, Math.max(11, zoom[camera] - e.deltaY * 0.002));
    dirty = true;
  }, { passive: false });
  // A jumpTo would cancel the user's gesture, so hold still while a button is down; a drag switches to free.
  // left pans, right rotates; other buttons start no map gesture
  map.getCanvasContainer().addEventListener('pointerdown', e => { if (e.button === 0 || e.button === 2) pointerDown = true; });
  const release = () => { pointerDown = false; dirty = true; };
  for (const type of ['pointerup', 'pointercancel', 'blur']) addEventListener(type, release);
  // a menu may swallow the pointerup; while the button is still held (right drag on macOS/Linux) it will come
  addEventListener('contextmenu', e => { if (!e.buttons) release(); });
  map.on('moveend', unpad);
  for (const type of ['dragstart', 'rotatestart', 'pitchstart']) {
    map.on(type, e => { if (e.originalEvent && camera !== 'free') setCamera('free'); });
  }
  map.on('zoom', () => { dirty = true; });  // the car's size follows the zoom

  // ---------- controls ----------
  function pressed(kind, value) {
    for (const b of document.querySelectorAll(`[data-${kind}]`)) b.setAttribute('aria-pressed', b.dataset[kind] === String(value));
  }
  function setPlaying(on) {
    if (on && now >= drive.track.t1) { now = drive.track.t0; snap = true; }
    playing = on;
    $('play').textContent = on ? 'Pause' : 'Play';
  }
  function seek(t) {
    now = Math.min(drive.track.t1, Math.max(drive.track.t0, t));
    snap = dirty = true;
  }

  // mouse clicks must not move focus, or Space would press that button instead of play/pause
  $('controls').addEventListener('mousedown', e => { if (e.target.closest('button')) e.preventDefault(); });
  $('play').onclick = () => setPlaying(!playing);
  $('controls').addEventListener('click', e => {
    const { rate: r, camera: c, color } = e.target.dataset;
    if (r) { rate = Number(r); pressed('rate', r); }
    if (c) setCamera(c);
    if (color) { colorMode = color; pressed('color', color); colorize(); }
  });
  addEventListener('keydown', e => {
    if (!drive || e.ctrlKey || e.metaKey || e.altKey) return;
    const onControl = e.target.closest?.('button, input');
    const mode = { 1: 'chase', 2: 'top', 3: 'free' }[e.key];
    if (e.code === 'Space' && !onControl) { e.preventDefault(); setPlaying(!playing); }
    else if (mode) setCamera(mode);
    else if ((e.key === 'ArrowLeft' || e.key === 'ArrowRight') && e.target === $('timeline')) {
      seek(now + (e.key === 'ArrowLeft' ? -10000 : 10000));
    }
  });

  // ---------- timeline ----------
  const timeline = $('timeline'), canvas = timeline.querySelector('canvas');
  function drawChart() {
    if (!drive) return;
    const { width, height } = canvas.getBoundingClientRect();
    canvas.width = width * devicePixelRatio;
    canvas.height = height * devicePixelRatio;
    const ctx = canvas.getContext('2d');
    ctx.scale(devicePixelRatio, devicePixelRatio);
    const { t0, t1 } = drive.track;
    const columns = Array.from({ length: Math.ceil(width) }, (_, x) => t0 + (x / width) * (t1 - t0));
    const speed = columns.map(drive.track.speed), power = columns.map(drive.track.power);
    const top = Math.max(50, ...speed.map(v => v ?? 0));
    const peak = Math.max(20, ...power.map(v => Math.abs(v ?? 0)));
    const zero = height * 0.65;  // power: drive up, regeneration down
    power.forEach((p, x) => {
      if (p == null) return;
      const h = p / peak * (p > 0 ? zero : height - zero);
      ctx.fillStyle = p > 0 ? 'rgba(255,140,0,.6)' : 'rgba(0,190,150,.8)';
      ctx.fillRect(x, Math.min(zero, zero - h), 1, Math.abs(h));
    });
    ctx.strokeStyle = '#fff';
    ctx.lineWidth = 1.5;
    ctx.beginPath();
    speed.forEach((v, x) => {
      if (v == null) return;
      ctx[x && speed[x - 1] != null ? 'lineTo' : 'moveTo'](x, height - 2 - v / top * (height - 4));
    });
    ctx.stroke();
    ctx.fillStyle = '#9aa4b2';
    ctx.fillText(`speed (white, max ${top.toFixed(0)} km/h) · power (±${peak.toFixed(0)} kW)`, 4, 10);
  }
  addEventListener('resize', () => { drawChart(); dirty = true; });

  const seekTo = e => {
    const r = canvas.getBoundingClientRect();
    seek(drive.track.t0 + (e.clientX - r.left) / r.width * (drive.track.t1 - drive.track.t0));
  };
  timeline.onpointerdown = e => { timeline.setPointerCapture(e.pointerId); seekTo(e); };
  timeline.onpointermove = e => { if (timeline.hasPointerCapture(e.pointerId)) seekTo(e); };

  // ---------- loop ----------
  let previous = performance.now(), blinkPhase = false;
  function frame(time) {
    requestAnimationFrame(frame);
    const seconds = Math.min(0.1, Math.max(0, (time - previous) / 1000));
    previous = time;
    if (!drive) return;
    if (playing) {
      now = Math.min(drive.track.t1, now + seconds * rate * 1000);
      if (now >= drive.track.t1) setPlaying(false);
      dirty = true;
    }
    const state = carState();
    const blink = has(state.lights, 48) && (time * 1.5 / 1000) % 1 < 0.5;
    if (!dirty && blink === blinkPhase) return;
    blinkPhase = blink;

    const car = position(now);
    follow(car, seconds);
    updateLayers(car, state);
    updateHud(state);
    const fraction = (now - drive.track.t0) / (drive.track.t1 - drive.track.t0);
    $('cursor').style.left = fraction * 100 + '%';
    timeline.setAttribute('aria-valuenow', Math.round((now - drive.track.t0) / 1000));
    // keep running until the chase camera has swung into place
    dirty = camera === 'chase' && Math.abs(((car.heading - bearing + 540) % 360) - 180) > 0.2;
  }
  requestAnimationFrame(frame);
})();
