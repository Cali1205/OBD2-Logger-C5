# Drive replay

Replays one recorded drive in 3D: map, terrain and buildings, a van driving along the track,
a trail colored by speed or power, a timeline and the car's values. No build step, no server.

## Use

1. Export a drive (needs `INFLUX_URL` and `INFLUX_TOKEN`, see the header of `export_trip.py`):

       python export_trip.py --list
       python export_trip.py --trip 2026-01-01T12:00:00

2. Open `index.html` in a current browser (double-click is fine).
3. Drop the `trip-*.json` file onto the page, or use **Choose file**.

Served over http, `index.html?src=URL` loads a JSON from that URL.

| Control | Action |
|---|---|
| Space | play / pause |
| 1 / 2 / 3 | chase, top-down (north up), free camera |
| Mouse wheel | zoom |
| Drag the map | switches to the free camera |
| Click or drag the timeline | seek (arrow keys: 10 s steps when it has focus) |

## Privacy

The export holds positions, including where you live; `*.json` here is ignored by git.
The file itself is not uploaded, but the browser requests map tiles
([OpenFreeMap](https://openfreemap.org)) and elevation tiles
([AWS Terrain Tiles](https://registry.opendata.aws/terrain-tiles/)) for the area of the drive,
and loads MapLibre GL JS and deck.gl from unpkg.

## How it works

- `track.js` (no DOM): CAM positions, filled with the logger's GPS where CAM pauses for more
  than 3 s; cubic Hermite interpolation from speed and heading, straight lines for gaps over 30 s.
  CAM times are reception times and jitter, so they are nudged (at most 0.8 s) to match speed
  and distance. Positions are not changed.
- `replay.js`: map, car, trail, cameras, timeline, HUD.

Test: `node test_track.mjs`

## Limits

- Car and trail are drawn on top of the map, so hills and buildings never hide them.
- Online only: libraries and tiles come from the internet.
- Files whose positions span more than 48 h are rejected.
