#!/usr/bin/env python3
"""Export one drive from InfluxDB 3 into a JSON file for the replay viewer (index.html).

    set INFLUX_URL=https://influx.example.org   INFLUX_TOKEN=...   (INFLUX_DB defaults to car)
    python export_trip.py --list                         # the last 20 trips
    python export_trip.py --trip 2026-12-14T18:28:26     # trip start as --list shows it (UTC)
    python export_trip.py --from 2026-12-14T18:20 --to 2026-12-14T18:45

The file holds positions (home!) - keep it out of git (*.json in this folder is ignored).

Format (version 1), columnar, times in ms since 1970 UTC, missing values null:
    {"version": 1, "vehicle": str, "start": ms, "end": ms, "trip": {trips row} | null,
     "cam":     {"t": [...], "<column>": [...]} for CAM_COLS   (own car's Car2X CAM, ~1 Hz, gaps while Car2X pauses)
     "signals": {"t": [...], "<column>": [...]} for SIG_COLS   (OBD round, every 5 s)}
"""
import argparse, datetime as dt, json, os, sys, urllib.parse, urllib.request

CAM_COLS = ["lat", "lon", "alt_m", "heading_deg", "speed_kmh", "steer_deg", "yaw_dps", "acc_long", "acc_lat",
            "curvature", "lights", "accel_ctl", "reverse"]
SIG_COLS = ["speed_kmh", "power_kw", "soc_pct", "range_km", "odometer_km", "outside_temp_c", "inside_temp_c",
            "torque_rear_nm", "accel_ms2", "current_a", "voltage_v", "gear_raw", "gps_lat", "gps_lon", "gps_alt"]


def query(sql):
    url = os.environ.get("INFLUX_URL", "").rstrip("/")
    tok = os.environ.get("INFLUX_TOKEN", "")
    if not url or not tok:
        sys.exit("set INFLUX_URL and INFLUX_TOKEN")
    q = urllib.parse.urlencode({"db": os.environ.get("INFLUX_DB", "car"), "q": sql, "format": "json"})
    req = urllib.request.Request(f"{url}/api/v3/query_sql?{q}", headers={"Authorization": "Bearer " + tok})
    return json.loads(urllib.request.urlopen(req, timeout=120).read() or b"[]")


def ms(t):
    """InfluxDB time string (UTC, no zone) or user input -> ms since 1970."""
    d = dt.datetime.fromisoformat(t.replace("Z", ""))
    return int(d.replace(tzinfo=dt.timezone.utc).timestamp() * 1000)


def iso(m):
    return dt.datetime.fromtimestamp(m / 1000, dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%S.%fZ")


def existing(table, wanted):
    have = {r["column_name"] for r in query(f"SELECT column_name FROM information_schema.columns WHERE table_name='{table}'")}
    return [c for c in wanted if c in have]


def columns(table, wanted, a, b):
    cols = existing(table, wanted)
    rows = query(f"SELECT {', '.join(['time', *cols])} FROM {table} WHERE time >= '{iso(a)}' AND time <= '{iso(b)}' ORDER BY time")
    out = {"t": [ms(r["time"]) for r in rows]}
    for c in cols:
        out[c] = [r.get(c) for r in rows]
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--trip", help="start time of a trip (UTC, as --list prints it)")
    ap.add_argument("--from", dest="frm")
    ap.add_argument("--to")
    ap.add_argument("-o", "--out")
    a = ap.parse_args()

    if a.list:
        for r in query("SELECT time, duration_s, distance_km, kwh_per_100km, vehicle FROM trips "
                       "WHERE time < '2100-01-01T00:00:00Z' ORDER BY time DESC LIMIT 20"):
            print(f"{r['time'][:19]}  {(r.get('duration_s') or 0) / 60:5.1f} min  {r.get('distance_km')} km  "
                  f"{r.get('kwh_per_100km')} kWh/100km  {r.get('vehicle')}")
        return

    trip = None
    if a.trip:
        rows = query(f"SELECT * FROM trips WHERE time = '{iso(ms(a.trip))[:19]}' OR "
                     f"(time >= '{iso(ms(a.trip) - 1000)}' AND time <= '{iso(ms(a.trip) + 1000)}') LIMIT 1")
        if not rows:
            sys.exit("no trip starts at that time - see --list")
        trip = rows[0]
        start = ms(trip["time"])
        frm, to = start - 60_000, start + int(trip.get("duration_s") or 0) * 1000 + 60_000
    elif a.frm and a.to:
        frm, to = ms(a.frm), ms(a.to)
    else:
        ap.error("--list, --trip or --from/--to")

    cam = columns("cam", CAM_COLS, frm, to)
    sig = columns("signals", SIG_COLS, frm, to)
    if not cam["t"] and not sig["t"]:
        sys.exit("no data in that time range")
    t_all = cam["t"] + sig["t"]
    doc = {"version": 1, "vehicle": (trip or {}).get("vehicle", ""), "start": min(t_all), "end": max(t_all),
           "trip": trip, "cam": cam, "signals": sig}
    out = a.out or os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                "trip-" + iso(doc["start"])[:16].replace(":", "") + ".json")
    with open(out, "w", encoding="utf-8") as f:
        json.dump(doc, f, separators=(",", ":"))
    print(f"{out}: {len(cam['t'])} CAM, {len(sig['t'])} OBD rows, {(doc['end'] - doc['start']) / 60000:.1f} min")


if __name__ == "__main__":
    main()
