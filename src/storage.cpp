#include "storage.h"

#include <Preferences.h>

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

void storage_erase() {
    Preferences p;
    if (p.begin(NS, false)) { p.clear(); p.end(); }
    if (p.begin("cw-bal", false)) { p.clear(); p.end(); }
}
