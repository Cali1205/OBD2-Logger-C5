"""Writes obd2logger.json, the Grafana dashboard for the logger's InfluxDB 3 data (SQL data source).

Tables the logger writes (see 3_firmware/components/core/session.c, line_to_lp):
  signals  one row per read round, tag vehicle, fields as named in profile_meb.c plus soc_pct, power_kw, vbat_v
  trips    one row per trip (time = start)
  charges  one row per charge (time = start)
  cam      the car's own Car2X CAMs (Car2X test firmware only)
Run: python make_dashboard.py
"""
import json
import pathlib

DS = {"type": "influxdb", "uid": "${ds}"}
WHERE = "$__timeFilter(time) AND vehicle = '${vehicle}'"
COLUMNS = "SELECT column_name FROM information_schema.columns WHERE table_name = 'signals' AND data_type IN ('Float64', 'Int64')"


def target(sql, ref="A"):
    return {"refId": ref, "datasource": DS, "rawQuery": True, "rawSql": sql, "format": "table"}


def unit_override(field, unit, decimals=None, name=None):
    props = [{"id": "unit", "value": unit}]
    if decimals is not None:
        props.append({"id": "decimals", "value": decimals})
    if name:
        props.append({"id": "displayName", "value": name})
    return {"matcher": {"id": "byName", "options": field}, "properties": props}


panels = []


def add(panel, x, y, w, h):
    panel.update(id=len(panels) + 1, gridPos={"x": x, "y": y, "w": w, "h": h}, datasource=DS)
    panels.append(panel)


def series(title, sql, unit, x, y, w=12, h=8, overrides=(), right=()):
    ov = list(overrides)
    for f in right:
        ov.append({"matcher": {"id": "byName", "options": f},
                   "properties": [{"id": "custom.axisPlacement", "value": "right"}]})
    add({"type": "timeseries", "title": title, "targets": [target(sql)],
         "fieldConfig": {"defaults": {"unit": unit, "custom": {"spanNulls": 600000, "lineWidth": 2, "fillOpacity": 8}},
                         "overrides": ov},
         "options": {"legend": {"displayMode": "list", "placement": "bottom"}, "tooltip": {"mode": "multi"}}},
        x, y, w, h)


def stat(title, sql, overrides, x, y, w, h=4):
    add({"type": "stat", "title": title, "targets": [target(sql)],
         "fieldConfig": {"defaults": {"color": {"mode": "fixed", "fixedColor": "text"}}, "overrides": overrides},
         "options": {"reduceOptions": {"calcs": ["lastNotNull"], "fields": "", "values": False},
                     "colorMode": "value", "graphMode": "none", "textMode": "value_and_name",
                     "justifyMode": "center", "orientation": "vertical"}},
        x, y, w, h)


# ---- the car now: last round in the time range
stat("Zuletzt gelesen",
     f"SELECT time, soc_pct, range_km, odometer_km, outside_temp_c, vbat_v FROM signals "
     f"WHERE {WHERE} AND soc_pct IS NOT NULL ORDER BY time DESC LIMIT 1",
     [unit_override("soc_pct", "percent", 0, "Ladestand"),
      unit_override("range_km", "lengthkm", 0, "Reichweite"),
      unit_override("odometer_km", "lengthkm", 0, "Kilometerstand"),
      unit_override("outside_temp_c", "celsius", 1, "Außen"),
      unit_override("vbat_v", "volt", 2, "12 V"),
      unit_override("time", "dateTimeFromNow", None, "Wann")],
     0, 0, 14)

# ---- totals over the time range
stat("Im Zeitraum",
     f"SELECT count(*) AS fahrten, sum(distance_km) AS km, sum(energy_kwh) AS kwh, "
     f"sum(energy_kwh) / sum(distance_km) * 100 AS kwh_100 FROM trips WHERE {WHERE}",
     [unit_override("fahrten", "none", 0, "Fahrten"),
      unit_override("km", "lengthkm", 0, "Gefahren"),
      unit_override("kwh", "kwatth", 1, "Verbraucht"),
      unit_override("kwh_100", "none", 1, "kWh/100 km")],
     14, 0, 10)

series("Ladestand und Reichweite",
       f"SELECT $__dateBin(time) AS time, avg(soc_pct) AS \"Ladestand\", avg(range_km) AS \"Reichweite\" "
       f"FROM signals WHERE {WHERE} GROUP BY 1 ORDER BY 1",
       "percent", 0, 4,
       overrides=[unit_override("Reichweite", "lengthkm", 0)], right=["Reichweite"])

series("Leistung und Geschwindigkeit",
       f"SELECT $__dateBin(time) AS time, avg(power_kw) AS \"Leistung\", avg(speed_kmh) AS \"Geschwindigkeit\" "
       f"FROM signals WHERE {WHERE} GROUP BY 1 ORDER BY 1",
       "kwatt", 12, 4,
       overrides=[unit_override("Geschwindigkeit", "velocitykmh", 0)], right=["Geschwindigkeit"])

series("Temperaturen",
       f"SELECT $__dateBin(time) AS time, min(batt_temp_min_c) AS \"Akku min\", max(batt_temp_max_c) AS \"Akku max\", "
       f"avg(outside_temp_c) AS \"Außen\", avg(inside_temp_c) AS \"Innen\" "
       f"FROM signals WHERE {WHERE} GROUP BY 1 ORDER BY 1",
       "celsius", 0, 12)

series("12-V-Batterie",
       f"SELECT $__dateBin(time) AS time, avg(vbat_v) AS \"Spannung (Logger)\", avg(aux12_soc_pct) AS \"Ladestand\" "
       f"FROM signals WHERE {WHERE} GROUP BY 1 ORDER BY 1",
       "volt", 12, 12,
       overrides=[unit_override("Ladestand", "percent", 0)], right=["Ladestand"])

# ---- where the car went
# colour from the "Farbe" dropdown; the layer needs a fixed field name, the legend shows the chosen one
add({"type": "geomap", "title": "Strecke (Farbe: ${mapvalue})",
     "targets": [target(f"SELECT time, gps_lat AS latitude, gps_lon AS longitude, ${{mapvalue}} AS farbe FROM signals "
                        f"WHERE {WHERE} AND gps_lat IS NOT NULL ORDER BY time LIMIT 20000")],
     "fieldConfig": {"defaults": {"color": {"mode": "continuous-GrYlRd"}},
                     "overrides": [{"matcher": {"id": "byName", "options": "farbe"},
                                    "properties": [{"id": "displayName", "value": "${mapvalue}"}]}]},
     # "fit": zooms to the route of the time range; zoom is the most it may zoom in (was 6: all of Germany)
     "options": {"view": {"id": "fit", "allLayers": True, "lastOnly": False, "padding": 5, "lat": 51, "lon": 10, "zoom": 17},
                 "controls": {"showZoom": True, "mouseWheelZoom": True},
                 "basemap": {"type": "osm-standard", "name": "Karte"},
                 "layers": [{"type": "route", "name": "Fahrt", "config": {"style": {
                     "size": {"fixed": 3}, "color": {"field": "farbe", "fixed": "blue"}}},
                     "location": {"mode": "coords", "latitude": "latitude", "longitude": "longitude"}},
                    # the route layer has no legend: small markers in the same colours carry the scale (and hover values)
                    {"type": "markers", "name": "Werte", "config": {"showLegend": True, "style": {
                        "size": {"fixed": 2}, "color": {"field": "farbe", "fixed": "blue"}, "opacity": 0.8}},
                     "location": {"mode": "coords", "latitude": "latitude", "longitude": "longitude"}}],
                 "tooltip": {"mode": "details"}}},
    0, 20, 24, 12)


def table(title, sql, overrides, x, y, w, h):
    add({"type": "table", "title": title, "targets": [target(sql)],
         "fieldConfig": {"defaults": {"decimals": 1}, "overrides": overrides},
         "options": {"showHeader": True, "cellHeight": "sm"}},
        x, y, w, h)


table("Fahrten",
      f"SELECT time, duration_s, distance_km, energy_kwh, kwh_per_100km, recup_kwh, soc_start, soc_end, "
      f"CASE WHEN speed_max_kmh >= 255 THEN NULL ELSE speed_max_kmh END AS speed_max_kmh, outside_temp_c "
      f"FROM trips WHERE {WHERE} ORDER BY time DESC",
      [unit_override("time", "dateTimeAsLocal", None, "Start"),
       unit_override("duration_s", "s", 0, "Dauer"),
       unit_override("distance_km", "lengthkm", 1, "Strecke"),
       unit_override("energy_kwh", "kwatth", 1, "Energie"),
       unit_override("kwh_per_100km", "none", 1, "kWh/100 km"),
       unit_override("recup_kwh", "kwatth", 1, "Rekuperiert"),
       unit_override("soc_start", "percent", 0, "SoC Start"),
       unit_override("soc_end", "percent", 0, "SoC Ende"),
       unit_override("speed_max_kmh", "velocitykmh", 0, "v max"),
       unit_override("outside_temp_c", "celsius", 1, "Außen")],
      0, 32, 24, 10)

table("Ladevorgänge",
      f"SELECT time, duration_s, energy_kwh, soc_start, soc_end, power_max_kw, power_avg_kw, "
      f"CASE WHEN dc = 1 THEN 'DC' ELSE 'AC' END AS art, outside_temp_c "
      f"FROM charges WHERE {WHERE} ORDER BY time DESC",
      [unit_override("time", "dateTimeAsLocal", None, "Start"),
       unit_override("duration_s", "s", 0, "Dauer"),
       unit_override("energy_kwh", "kwatth", 1, "Geladen"),
       unit_override("soc_start", "percent", 0, "SoC Start"),
       unit_override("soc_end", "percent", 0, "SoC Ende"),
       unit_override("power_max_kw", "kwatt", 1, "Leistung max"),
       unit_override("power_avg_kw", "kwatt", 1, "Leistung Ø"),
       unit_override("art", "string", None, "Art"),
       unit_override("outside_temp_c", "celsius", 1, "Außen")],
      0, 42, 24, 8)

# ---- any values, picked in the "Werte" dropdown; raw rounds, since avg() would need one term per value
series("Werte nach Wahl",
       f"SELECT time, ${{signal:csv}} FROM signals WHERE {WHERE} ORDER BY time LIMIT 50000",
       "none", 0, 50, w=24, h=10)

# ---- battery health: the BMS's usable capacity (AKKU11 22 2AB2) against the new car's; years, not the picked range
SOH = (f"SELECT {{bin}} AS time, avg(battery_kwh) / ${{nominal_kwh}} * 100 AS soh, avg(battery_kwh) AS kwh, "
       f"max(odometer_km) AS km FROM signals WHERE {WHERE} AND battery_kwh IS NOT NULL")
stat("Akku-Zustand", SOH.replace("{bin}", "max(time)") + " AND time > now() - interval '30 days'",
     [unit_override("soh", "percent", 1, "SoH"), unit_override("kwh", "kwatth", 1, "Nutzbar"),
      unit_override("km", "lengthkm", 0, "bei"), unit_override("time", "dateTimeFromNow", None, "Stand")],
     0, 60, 8, 8)
panels[-1]["timeFrom"] = "30d"
series("Akku-Zustand über die Jahre (Tagesmittel; kalt liest der BMS etwas weniger)",
       SOH.replace("{bin}", "date_bin(interval '1 day', time)") + " GROUP BY 1 ORDER BY 1",
       "percent", 8, 60, w=16, h=8,
       overrides=[unit_override("soh", "percent", 1, "SoH"), unit_override("kwh", "kwatth", 1, "Nutzbar"),
                  unit_override("km", "lengthkm", 0, "Kilometerstand")],
       right=["kwh", "km"])
panels[-1]["timeFrom"] = "5y"

# ---- Car2X (test firmware, branch car2x-poc): the car's own CAMs, table cam, ~1 line/s
add({"type": "row", "title": "Car2X (eigene CAM-Nachrichten)", "collapsed": False, "panels": []}, 0, 68, 24, 1)
CAM = f"FROM cam WHERE {WHERE} GROUP BY 1 ORDER BY 1"
series("Geschwindigkeit: Car2X und OBD",
       f"SELECT COALESCE(c.time, s.time) AS time, c.speed_kmh AS \"Car2X\", s.speed_kmh AS \"OBD\" FROM "
       f"(SELECT $__dateBin(time) AS time, avg(speed_kmh) AS speed_kmh {CAM}) c FULL JOIN "
       f"(SELECT $__dateBin(time) AS time, avg(speed_kmh) AS speed_kmh FROM signals WHERE {WHERE} GROUP BY 1) s "
       f"ON c.time = s.time ORDER BY 1",
       "velocitykmh", 0, 69)
series("Beschleunigung",
       f"SELECT $__dateBin(time) AS time, avg(acc_long) AS \"längs\", avg(acc_lat) AS \"quer\" {CAM}",
       "accMS2", 12, 69)
series("Gierrate und Lenkwinkel",
       f"SELECT $__dateBin(time) AS time, avg(yaw_dps) AS \"Gierrate\", avg(steer_deg) AS \"Lenkwinkel\" {CAM}",
       "none", 0, 77,
       overrides=[unit_override("Gierrate", "none", 1, "Gierrate (°/s)"), unit_override("Lenkwinkel", "degree", 0)],
       right=["Lenkwinkel"])
series("Höhe (Car2X)",
       f"SELECT $__dateBin(time) AS time, avg(alt_m) AS \"Höhe\" {CAM}",
       "lengthm", 12, 77)
series("Car2X-Empfang (pro Leserunde)",
       f"SELECT $__dateBin(time) AS time, sum(v2x_ego) AS \"eigene\", sum(v2x_frames) - sum(v2x_ego) AS \"fremde\", "
       f"avg(v2x_rssi_ego) AS \"Signal\", max(v2x_win_ms) / 1000 AS \"WLAN-Fenster\" "
       f"FROM signals WHERE {WHERE} AND v2x_frames IS NOT NULL GROUP BY 1 ORDER BY 1",
       "none", 0, 85, w=12,
       overrides=[unit_override("Signal", "dBm", 0), unit_override("WLAN-Fenster", "s", 1)],
       right=["Signal", "WLAN-Fenster"])
series("Kurs und Krümmung",
       f"SELECT $__dateBin(time) AS time, avg(heading_deg) AS \"Kurs\", avg(curvature) AS \"Krümmung\" {CAM}",
       "degree", 12, 85,
       overrides=[unit_override("Krümmung", "none", 4, "Krümmung (1/m, + links)")], right=["Krümmung"])


def bits(col, names):
    # raw lines, not max() per time bin: zoomed out, one short brake per bin painted the whole bar
    sel = ", ".join(f"CASE WHEN (CAST({col} AS BIGINT) & {b}) > 0 THEN 1 ELSE 0 END AS \"{n}\"" for b, n in names)
    return f"SELECT time, {sel} FROM cam WHERE {WHERE} AND {col} >= 0 ORDER BY time LIMIT 50000"


# CDD bit strings, first bit = highest value (see components/core/include/v2x.h)
LIGHTS = [(32, "Blinker links"), (16, "Blinker rechts"), (128, "Abblendlicht"), (64, "Fernlicht"),
          (8, "Tagfahrlicht"), (2, "Nebellicht"), (1, "Standlicht"), (4, "Rückfahrlicht")]
CTL = [(4, "ACC aktiv"), (2, "Tempomat"), (1, "Begrenzer"), (64, "Bremspedal"), (32, "Gaspedal"),
       (16, "Notbremsung"), (8, "Kollisionswarnung")]
add({"type": "state-timeline", "title": "Licht, Pedale und Assistenten (Car2X)",
     "targets": [target(bits("lights", LIGHTS), "A"), target(bits("accel_ctl", CTL), "B"),
                 target(f"SELECT time, reverse AS \"Rückwärtsgang\" FROM cam WHERE {WHERE} AND reverse >= 0 ORDER BY time LIMIT 50000", "C")],
     "fieldConfig": {"defaults": {"color": {"mode": "thresholds"},
                                  "thresholds": {"mode": "absolute", "steps": [{"color": "transparent", "value": None},
                                                                               {"color": "green", "value": 1}]},
                                  "mappings": [{"type": "value", "options": {"0": {"text": "aus"}, "1": {"text": "an"}}}],
                                  "custom": {"fillOpacity": 80, "lineWidth": 0, "insertNulls": 5000}},  # no line for 5 s: gap, not a held value
                     "overrides": [{"matcher": {"id": "byName", "options": n},
                                    "properties": [{"id": "thresholds", "value": {"mode": "absolute", "steps": [
                                        {"color": "transparent", "value": None}, {"color": c, "value": 1}]}}]}
                                   for n, c in [("Blinker links", "orange"), ("Blinker rechts", "orange"),
                                                ("Fernlicht", "blue"), ("Bremspedal", "red"), ("Notbremsung", "dark-red"),
                                                ("Kollisionswarnung", "dark-red"), ("Rückfahrlicht", "purple"),
                                                ("Rückwärtsgang", "purple")]]},
     "options": {"showValue": "never", "mergeValues": True, "rowHeight": 0.8, "alignValue": "left",
                 "legend": {"showLegend": False}, "tooltip": {"mode": "multi"}}},
    0, 93, 24, 12)

add({"type": "geomap", "title": "Strecke laut Car2X (Farbe: Querbeschleunigung)",
     "targets": [target(f"SELECT time, lat AS latitude, lon AS longitude, acc_lat AS quer, speed_kmh FROM cam "
                        f"WHERE {WHERE} AND lat IS NOT NULL ORDER BY time LIMIT 20000")],
     "fieldConfig": {"defaults": {"color": {"mode": "continuous-BlYlRd"}},
                     "overrides": [unit_override("quer", "accMS2", 1, "Querbeschleunigung")]},
     "options": {"view": {"id": "fit", "allLayers": True, "lastOnly": False, "padding": 5, "lat": 51, "lon": 10, "zoom": 17},
                 "controls": {"showZoom": True, "mouseWheelZoom": True},
                 "basemap": {"type": "osm-standard", "name": "Karte"},
                 # the route layer follows the shared crosshair (marks the hovered moment); markers carry the colours
                 "layers": [{"type": "route", "name": "Fahrt", "config": {"style": {
                     "size": {"fixed": 2}, "color": {"fixed": "blue"}}},
                     "location": {"mode": "coords", "latitude": "latitude", "longitude": "longitude"}},
                    {"type": "markers", "name": "Car2X", "config": {"showLegend": True, "style": {
                     "size": {"fixed": 3}, "color": {"field": "quer", "fixed": "blue"}, "opacity": 0.9}},
                     "location": {"mode": "coords", "latitude": "latitude", "longitude": "longitude"}}],
                 "tooltip": {"mode": "details"}}},
    0, 105, 24, 12)

table("Alle Car2X-Werte (neueste zuerst)",
      f"SELECT time, speed_kmh, heading_deg, acc_long, acc_lat, yaw_dps, curvature, steer_deg, alt_m, "
      f"accel_ctl, lights, reverse, lat, lon, tst FROM cam WHERE {WHERE} ORDER BY time DESC LIMIT 2000",
      [unit_override("lat", "none", 6), unit_override("lon", "none", 6), unit_override("tst", "none", 0),
       unit_override("accel_ctl", "none", 0), unit_override("lights", "none", 0), unit_override("reverse", "none", 0),
       unit_override("curvature", "none", 4)], 0, 117, 24, 10)

dashboard = {
    "uid": "obd2logger",
    "title": "OBD2 Logger",
    "tags": ["obd2logger"],
    "timezone": "browser",
    "schemaVersion": 41,
    "time": {"from": "now-7d", "to": "now"},
    "refresh": "",
    "graphTooltip": 1,       # shared crosshair: hovering a plot marks the same moment in the others and on the maps
    "templating": {"list": [
        {"name": "ds", "label": "Datenquelle", "type": "datasource", "query": "influxdb", "regex": ".*car.*|.*OBD2.*"},
        {"name": "vehicle", "label": "Fahrzeug", "type": "query", "datasource": DS, "refresh": 2,
         # Grafana's InfluxDB variable support reads `query`, not `rawSql` (that is for panels only)
         "query": {"refId": "V", "query": "SELECT DISTINCT vehicle FROM signals WHERE time > now() - interval '90 days'"},
         "definition": "SELECT DISTINCT vehicle FROM signals"},
        {"name": "signal", "label": "Werte", "type": "query", "datasource": DS, "refresh": 1,
         "multi": True, "includeAll": False, "sort": 1,
         "current": {"text": ["soc_pct"], "value": ["soc_pct"]},
         "query": {"refId": "S", "query": COLUMNS}, "definition": "numeric columns of signals"},
        {"name": "mapvalue", "label": "Farbe (Karte)", "type": "query", "datasource": DS, "refresh": 1,
         "multi": False, "includeAll": False, "sort": 1,
         "current": {"text": "speed_kmh", "value": "speed_kmh"},
         "query": {"refId": "M", "query": COLUMNS}, "definition": "numeric columns of signals"},
        # ID. Buzz 77 kWh net (82 gross); the LWB has 86
        {"name": "nominal_kwh", "label": "Akku neu (kWh netto)", "type": "textbox", "query": "77",
         "current": {"text": "77", "value": "77"}},
    ]},
    "panels": panels,
}

out = pathlib.Path(__file__).with_name("obd2logger.json")
out.write_text(json.dumps(dashboard, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
print(f"{out.name}: {len(panels)} panels")
