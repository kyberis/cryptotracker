#include "storage.h"

#include <Preferences.h>

#include "state.h"

static const char *NS = "cw-cfg";

void storage_load(CwConfig &c) {
    config_defaults(c);
    Preferences p;
    if (!p.begin(NS, true)) return;
    String js = p.getString("json", "");
    p.end();
    if (js.isEmpty()) return;
    JsonDocument doc;
    if (deserializeJson(doc, js)) return;
    char err[80];
    if (!config_apply_json(c, doc.as<JsonVariantConst>(), err, sizeof err))
        Serial.printf("[CFG] stored config rejected: %s\n", err);
}

bool storage_save(const CwConfig &c) {
    JsonDocument doc;
    config_to_json(c, doc.to<JsonObject>(), true);
    String js;
    serializeJson(doc, js);
    Preferences p;
    if (!p.begin(NS, false)) return false;
    bool ok = p.putString("json", js) == js.length();
    p.end();
    return ok;
}

void storage_load_ranges(uint8_t &dash, uint8_t &detail) {
    dash = detail = RANGE_24H;
    Preferences p;
    if (!p.begin("cw-ui", true)) return;
    dash = p.getUChar("rd", RANGE_24H);
    detail = p.getUChar("rt", RANGE_24H);
    p.end();
}

void storage_save_ranges(uint8_t dash, uint8_t detail) {
    Preferences p;
    if (!p.begin("cw-ui", false)) return;
    p.putUChar("rd", dash);  // Preferences skips the write when the value is unchanged
    p.putUChar("rt", detail);
    p.end();
}

void storage_erase() {
    Preferences p;
    if (p.begin(NS, false)) { p.clear(); p.end(); }
    if (p.begin("cw-bal", false)) { p.clear(); p.end(); }
    if (p.begin("cw-ui", false)) { p.clear(); p.end(); }
}
