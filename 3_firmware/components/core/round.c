/* A read round: which decoded values feed trips and charges, and the fields derived from them. */
#include "core.h"
#include <stddef.h>
#include <string.h>

#define F(m) offsetof(sample_t, m)
static const struct { const char *name; uint16_t val, has; } feeds[] = {    /* has 0: no flag of its own */
    { "speed_kmh", F(speed), F(has_speed) },           { "current_a", F(current_a), F(has_current) },
    { "voltage_v", F(voltage_v), F(has_voltage) },     { "odometer_km", F(odo), F(has_odo) },
    { "discharge_kwh", F(dis_kwh), F(has_dis) },       { "charged_kwh", F(chg_kwh), F(has_chg) },
    { "outside_temp_c", F(outside_c), F(has_temp) },   { "gps_lat", F(lat), 0 },
    { "gps_lon", F(lon), F(has_gps) },                 /* pf_decode gives lat and lon both or neither */
};
#undef F

void round_value(sample_t *x, double *soc_raw, const char *name, double v)
{
    if (!strcmp(name, "soc_raw")) { *soc_raw = v; return; }
    for (size_t i = 0; i < sizeof feeds / sizeof feeds[0]; i++) {
        if (strcmp(name, feeds[i].name)) continue;
        *(double *)((char *)x + feeds[i].val) = v;
        if (feeds[i].has) *(bool *)((char *)x + feeds[i].has) = true;
        return;
    }
}

size_t round_derived(char *line, size_t cap, size_t len, sample_t *x, double soc_raw)
{
    double bms = meb_soc_bms(soc_raw);
    x->soc = meb_soc_hmi(bms); x->has_soc = true;
    len = lp_field(line, cap, len, "soc_bms_pct", bms);
    len = lp_field(line, cap, len, "soc_pct", x->soc);
    if (x->has_current && x->has_voltage) len = lp_field(line, cap, len, "power_kw", x->current_a * x->voltage_v / 1000.0);
    return len;
}
