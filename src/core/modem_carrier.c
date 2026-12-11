#include "sim7600/modem.h"

#include "sim7600/str.h"

static int name_is(const char *name, const char *lower) {
    char buf[64];
    if (name == NULL || name[0] == '\0' || lower == NULL) {
        return 0;
    }
    sim_copy(buf, sizeof buf, name);
    sim_lower(buf);
    return sim_eq(buf, lower);
}

static int imsi_has(const char *imsi, const char *prefix) {
    size_t i;
    if (imsi == NULL || prefix == NULL) {
        return 0;
    }
    for (i = 0; prefix[i] != '\0'; i++) {
        if (imsi[i] != prefix[i]) {
            return 0;
        }
    }
    return 1;
}

sim_status carrier_lookup(const char *name, const char *imsi, char *apn, size_t apn_n, char *mmsc, size_t mmsc_n,
                          char *proxy, size_t proxy_n) {
    const char *use_apn = "";
    const char *use_mmsc = "";
    const char *use_proxy = "";
    if (apn == NULL || mmsc == NULL || proxy == NULL || apn_n == 0 || mmsc_n == 0 || proxy_n == 0) {
        return SIM_ERR;
    }
    if (name_is(name, "fizz")) {
        use_apn = "mobile.bm";
        use_mmsc = "http://mms.mobile.bm";
        use_proxy = "mmsproxy.mobile.bm:80";
    } else if (name_is(name, "videotron") || imsi_has(imsi, "302500") || imsi_has(imsi, "302510") ||
               imsi_has(imsi, "302520")) {
        use_apn = "media.ng";
        use_mmsc = "http://media.videotron.com";
    } else if (name_is(name, "freedom") || imsi_has(imsi, "302490")) {
        use_apn = "internet.freedommobile.ca";
        use_mmsc = "http://mms.freedommobile.ca";
        use_proxy = "74.115.197.70:8080";
    } else if (name_is(name, "rogers") || imsi_has(imsi, "302720")) {
        use_apn = "ltemobile.apn";
        use_mmsc = "http://mms.gprs.rogers.com";
        use_proxy = "mmsproxy.rogers.com:80";
    } else if (name_is(name, "fido") || imsi_has(imsi, "302370")) {
        use_apn = "LTEMOBILE.APN";
        use_mmsc = "http://mms.gprs.rogers.com";
        use_proxy = "mmsproxy.rogers.com:80";
    } else if (name_is(name, "telus") || imsi_has(imsi, "302220")) {
        use_apn = "sp.telus.com";
        use_mmsc = "http://aliasredirect.net/proxy/mmsc";
        use_proxy = "mmscproxy.mobility.ca:8799";
    } else if (name_is(name, "koodo")) {
        use_apn = "sp.koodo.com";
        use_mmsc = "http://aliasredirect.net/proxy/koodo/mmsc";
        use_proxy = "mmscproxy.mobility.ca:8799";
    } else if (name_is(name, "bell") || name_is(name, "bell mobility") || imsi_has(imsi, "302610") ||
               imsi_has(imsi, "302630") || imsi_has(imsi, "302640")) {
        use_apn = "pda.bell.ca";
        use_mmsc = "http://mms.bell.ca/mms/wapenc";
        use_proxy = "web.wireless.bell.ca:80";
    }
    sim_copy(apn, apn_n, use_apn);
    sim_copy(mmsc, mmsc_n, use_mmsc);
    sim_copy(proxy, proxy_n, use_proxy);
    return SIM_OK;
}
