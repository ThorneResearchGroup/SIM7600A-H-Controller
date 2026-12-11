#include "sim7600/modem.h"

#include "modem_field.h"
#include "sim7600/str.h"

#include <gps.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

sim_status gps_power_command(int on, char *out, size_t n) {
    if (out == NULL) {
        return SIM_ERR;
    }
    if (on) {
        sim_copy(out, n, "AT+CGPS=1");
        return SIM_OK;
    }
    sim_copy(out, n, "AT+CGPS=0");
    return SIM_OK;
}

sim_status gps_query_command(char *out, size_t n) {
    if (out == NULL) {
        return SIM_ERR;
    }
    sim_copy(out, n, "AT+CGPSINFO");
    return SIM_OK;
}

static double nmea_degrees(const char *field, int deg_digits) {
    double value;
    double deg;
    double minutes;
    if (field == NULL || field[0] == '\0' || deg_digits < 2) {
        return 0;
    }
    value = strtod(field, NULL);
    deg = (double)((int)(value / 100.0));
    minutes = value - deg * 100.0;
    (void)deg_digits;
    return deg + minutes / 60.0;
}

static void apply_hemi(double *value, const char *hemi, char neg) {
    if (value == NULL || hemi == NULL) {
        return;
    }
    if (hemi[0] == neg) {
        *value = -*value;
    }
}

sim_status gps_parse_info(const char *line, gps_fix *out) {
    const char *p;
    char lat[32];
    char ns[8];
    char lon[32];
    char ew[8];
    char date[16];
    char tim[24];
    char alt[24];
    char speed[24];
    char course[24];
    if (out == NULL || !sim_has(line, "+CGPSINFO:")) {
        return SIM_ERR;
    }
    memset(out, 0, sizeof *out);
    p = after_colon(line);
    if (p == NULL) {
        return SIM_ERR;
    }
    next_field(&p, lat, sizeof lat);
    next_field(&p, ns, sizeof ns);
    next_field(&p, lon, sizeof lon);
    next_field(&p, ew, sizeof ew);
    next_field(&p, date, sizeof date);
    next_field(&p, tim, sizeof tim);
    next_field(&p, alt, sizeof alt);
    next_field(&p, speed, sizeof speed);
    next_field(&p, course, sizeof course);
    if (lat[0] == '\0' || lon[0] == '\0') {
        return SIM_OK;
    }
    out->valid = 1;
    out->fix = 1;
    out->lat = nmea_degrees(lat, 2);
    out->lon = nmea_degrees(lon, 3);
    apply_hemi(&out->lat, ns, 'S');
    apply_hemi(&out->lon, ew, 'W');
    out->alt = strtod(alt, NULL);
    out->speed = strtod(speed, NULL);
    out->course = strtod(course, NULL);
    sim_fmt(out->utc, sizeof out->utc, "%s %s", date, tim);
    return SIM_OK;
}

static int nmea_checksum(const char *sentence) {
    const char *star;
    const char *p;
    unsigned got = 0;
    unsigned calc = 0;
    char *end = NULL;
    if (sentence == NULL || sentence[0] != '$') {
        return 0;
    }
    star = strchr(sentence, '*');
    if (star == NULL || star[1] == '\0') {
        return 0;
    }
    for (p = sentence + 1; p < star; p++) {
        calc ^= (unsigned char)*p;
    }
    got = (unsigned)strtoul(star + 1, &end, 16);
    if (end == star + 1) {
        return 0;
    }
    return calc == got;
}

sim_status nmea_parse(const char *sentence, gps_fix *out) {
    char body[128];
    char lat[32];
    char ns[8];
    char lon[32];
    char ew[8];
    char fix[8];
    char sats[8];
    char alt[24];
    char speed[24];
    char course[24];
    char tim[24];
    char date[16];
    const char *p;
    int gga;
    if (out == NULL || sentence == NULL) {
        return SIM_ERR;
    }
    memset(out, 0, sizeof *out);
    if (!nmea_checksum(sentence)) {
        return SIM_ERR;
    }
    gga = sim_has(sentence, "GGA,");
    if (!gga && !sim_has(sentence, "RMC,")) {
        return SIM_UNSUPPORTED;
    }
    sim_copy(body, sizeof body, sentence + 1);
    p = strchr(body, '*');
    if (p != NULL) {
        body[p - body] = '\0';
    }
    p = body;
    next_field(&p, tim, sizeof tim);
    if (gga) {
        next_field(&p, tim, sizeof tim);
        next_field(&p, lat, sizeof lat);
        next_field(&p, ns, sizeof ns);
        next_field(&p, lon, sizeof lon);
        next_field(&p, ew, sizeof ew);
        next_field(&p, fix, sizeof fix);
        next_field(&p, sats, sizeof sats);
        next_field(&p, alt, sizeof alt);
        next_field(&p, alt, sizeof alt);
        out->fix = (int)strtol(fix, NULL, 10);
        out->sats = (int)strtol(sats, NULL, 10);
        out->alt = strtod(alt, NULL);
        out->valid = out->fix > 0;
    } else {
        char status[8];
        next_field(&p, tim, sizeof tim);
        next_field(&p, status, sizeof status);
        next_field(&p, lat, sizeof lat);
        next_field(&p, ns, sizeof ns);
        next_field(&p, lon, sizeof lon);
        next_field(&p, ew, sizeof ew);
        next_field(&p, speed, sizeof speed);
        next_field(&p, course, sizeof course);
        next_field(&p, date, sizeof date);
        out->valid = status[0] == 'A';
        out->fix = out->valid;
        out->speed = strtod(speed, NULL);
        out->course = strtod(course, NULL);
        sim_fmt(out->utc, sizeof out->utc, "%s %s", date, tim);
    }
    if (lat[0] == '\0') {
        out->valid = 0;
        return SIM_OK;
    }
    out->lat = nmea_degrees(lat, 2);
    out->lon = nmea_degrees(lon, 3);
    apply_hemi(&out->lat, ns, 'S');
    apply_hemi(&out->lon, ew, 'W');
    if (gga) {
        sim_copy(out->utc, sizeof out->utc, tim);
    }
    return SIM_OK;
}

sim_status gps_fix_from_tpv(const char *json, gps_fix *out) {
    struct gps_data_t data;
    if (out == NULL) {
        return SIM_ERR;
    }
    memset(out, 0, sizeof *out);
    if (json == NULL) {
        return SIM_ERR;
    }
    memset(&data, 0, sizeof data);
    if (gps_unpack(json, &data) < 0) {
        return SIM_ERR;
    }
    if (data.fix.mode != 2 && data.fix.mode != 3) {
        return SIM_ERR;
    }
    out->valid = 1;
    out->fix = data.fix.mode;
    out->lat = data.fix.latitude;
    out->lon = data.fix.longitude;
    if (isfinite(data.fix.altitude)) {
        out->alt = data.fix.altitude;
    } else if (isfinite(data.fix.altHAE)) {
        out->alt = data.fix.altHAE;
    } else if (isfinite(data.fix.altMSL)) {
        out->alt = data.fix.altMSL;
    }
    if (isfinite(data.fix.speed)) {
        out->speed = data.fix.speed;
    }
    if (isfinite(data.fix.track)) {
        out->course = data.fix.track;
    }
    return SIM_OK;
}
