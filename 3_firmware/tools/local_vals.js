/* Readings the logger takes on top of jolt's profile, for gen_profile.js and gen_signals_swift.js
 * (jolt's meb.js stays untouched). gps_alt: height above sea level from the same OCU answer. */
module.exports = (p) => {
  const gps = p.vals.find((r) => r.decode === "gps_lat");
  if (!gps) throw new Error("no gps_lat row in the profile for gps_alt");
  (gps.also = gps.also || []).push({ name: "gps_alt", title: "Höhe (Auto)", unit: "m", put: 0, decode: "gps_alt" });
};
