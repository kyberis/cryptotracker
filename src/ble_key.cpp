#include "ble_key.h"

#include <Arduino.h>
#include <NimBLEDevice.h>
#include <NimBLEHIDDevice.h>
#include <Preferences.h>

#include "ble_rpa.h"
#include "serial_cmd.h"

static uint8_t s_irk[16];                 // big-endian (ble_rpa.h order)
static volatile bool s_paired = false;
static volatile KeyEnroll s_enroll = ENROLL_IDLE;
static uint32_t s_enroll_until = 0;
static volatile bool s_got_irk = false;   // set by the host task, handled in ble_key_poll()
static uint8_t s_new_irk[16];
static volatile bool s_auth_done = false;
static uint8_t s_ota_le[6];               // address the phone connected with (its current RPA)
static uint32_t s_auth_ms = 0;
static volatile bool s_battery = false, s_log = false;
static volatile int8_t s_last_rssi = 0;
static volatile uint32_t s_last_ms = 0;
static QueueHandle_t s_q;
static volatile uint32_t s_adv_seen = 0, s_rpa_seen = 0;  // diagnostics: all adverts / resolvable ones
static NimBLEServer *s_srv;
static NimBLEHIDDevice *s_hid;

// Standard boot keyboard report map: only there so iOS lists the device for pairing.
static uint8_t REPORT_MAP[] = {
    0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x85, 0x01, 0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7, 0x15, 0x00,
    0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02, 0x95, 0x01, 0x75, 0x08, 0x81, 0x01, 0x95, 0x06,
    0x75, 0x08, 0x15, 0x00, 0x25, 0x65, 0x05, 0x07, 0x19, 0x00, 0x29, 0x65, 0x81, 0x00, 0xC0};

static void to_display(const uint8_t *le, uint8_t *be, int n) {
    for (int i = 0; i < n; ++i) be[i] = le[n - 1 - i];
}

class ScanCb : public NimBLEAdvertisedDeviceCallbacks {
    void onResult(NimBLEAdvertisedDevice *d) override {
        ++s_adv_seen;
        if (!s_paired) return;
        NimBLEAddress a = d->getAddress();
        if (a.getType() != BLE_ADDR_RANDOM) return;
        uint8_t addr[6];
        to_display(a.getNative(), addr, 6);
        if ((addr[0] & 0xC0) == 0x40) ++s_rpa_seen;
        if (!cw::rpa_matches(s_irk, addr)) return;
        KeySighting k{millis(), (int8_t)d->getRSSI()};
        s_last_rssi = k.rssi;
        s_last_ms = k.ms;
        xQueueSend(s_q, &k, 0);  // drop when full
    }
};
static ScanCb s_scan_cb;

class ServerCb : public NimBLEServerCallbacks {
    // iOS connects to a HID accessory without pairing until something needs encryption:
    // ask for it right away so the phone bonds and distributes its IRK.
    void onConnect(NimBLEServer *, ble_gap_conn_desc *desc) override {
        CW_LOG("[KEY] phone connected, requesting pairing\n");
        NimBLEDevice::startSecurity(desc->conn_handle);
    }
    void onAuthenticationComplete(ble_gap_conn_desc *desc) override {
        CW_LOG("[KEY] auth complete enc=%d bonded=%d\n", desc->sec_state.encrypted, desc->sec_state.bonded);
        if (!desc->sec_state.encrypted || !desc->sec_state.bonded) return;
        memcpy(s_ota_le, desc->peer_ota_addr.val, 6);
        s_auth_ms = millis();
        s_auth_done = true;  // the bond is written to the store after this callback: read it in poll
    }
};
static ServerCb s_srv_cb;

static void scan_start() {
    NimBLEScan *sc = NimBLEDevice::getScan();
    if (sc->isScanning()) sc->stop();
    if (!s_paired) return;
    sc->setAdvertisedDeviceCallbacks(&s_scan_cb, true);
    sc->setActiveScan(false);
    sc->setDuplicateFilter(false);
    sc->setMaxResults(0);
    sc->setInterval(s_battery ? 1000 : 100);
    sc->setWindow(s_battery ? 100 : 50);
    sc->start(0, nullptr, false);
}

void ble_key_start() {
    s_q = xQueueCreate(16, sizeof(KeySighting));
    Preferences p;
    if (p.begin("cw-key", true)) {
        s_paired = p.getBytes("irk", s_irk, 16) == 16;
        p.end();
    }
    NimBLEDevice::init("Crypto Leaf");
    NimBLEDevice::setSecurityAuth(true, false, true);
    NimBLEDevice::setSecurityIOCap(BLE_HS_IO_NO_INPUT_OUTPUT);
    // Ask the phone (the initiator) to distribute its identity key (IRK).
    NimBLEDevice::setSecurityInitKey(BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID);
    NimBLEDevice::setSecurityRespKey(BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID);
    scan_start();
    CW_LOG("[KEY] %s\n", s_paired ? "paired, scanning" : "not paired");
}

bool ble_key_enroll_start(uint32_t ms) {
    if (s_enroll == ENROLL_WAITING) return false;
    NimBLEDevice::getScan()->stop();
    NimBLEDevice::deleteAllBonds();
    if (!s_srv) {
        s_srv = NimBLEDevice::createServer();
        s_srv->setCallbacks(&s_srv_cb);
        s_hid = new NimBLEHIDDevice(s_srv);
        s_hid->manufacturer()->setValue("Crypto Leaf");
        s_hid->pnp(0x02, 0xe502, 0xa111, 0x0210);
        s_hid->hidInfo(0x00, 0x01);
        s_hid->reportMap(REPORT_MAP, sizeof REPORT_MAP);
        s_hid->inputReport(1);
        s_hid->startServices();
    }
    s_srv->advertiseOnDisconnect(true);
    NimBLEAdvertising *adv = NimBLEDevice::getAdvertising();
    adv->setAppearance(0x03C1);  // HID keyboard
    adv->addServiceUUID(s_hid->hidService()->getUUID());
    adv->setScanResponse(true);
    adv->start();
    s_got_irk = false;
    s_auth_done = false;
    s_last_ms = 0;  // don't report the previous phone's signal
    s_enroll_until = millis() + ms;
    s_enroll = ENROLL_WAITING;
    CW_LOG("[KEY] enrollment open for %lu s\n", (unsigned long)(ms / 1000));
    return true;
}

static void enroll_end(KeyEnroll result) {
    NimBLEDevice::getAdvertising()->stop();
    if (s_srv) {
        s_srv->advertiseOnDisconnect(false);
        for (uint16_t h : s_srv->getPeerDevices()) s_srv->disconnect(h);
    }
    NimBLEDevice::deleteAllBonds();  // only the IRK is kept; iOS may "forget" the keyboard
    s_enroll = result;
    scan_start();
    CW_LOG("[KEY] enrollment %s\n", result == ENROLL_DONE ? "done" : "failed");
}

void ble_key_poll() {
    static uint32_t last_check = 0;
    if (s_enroll != ENROLL_WAITING) {
        // Starting the scan right after enrollment can fail while the phone's link is still
        // closing: keep retrying while paired.
        if (s_paired && millis() - last_check > 2000) {
            last_check = millis();
            if (!NimBLEDevice::getScan()->isScanning()) scan_start();
        }
        return;
    }
    if (s_auth_done && !s_got_irk && millis() - s_auth_ms > 500) {
        s_auth_done = false;
        // The only bond (all are deleted when enrollment starts): read the phone's IRK.
        struct ble_store_key_sec key = {};
        struct ble_store_value_sec val = {};
        memset(&key.peer_addr, 0, sizeof key.peer_addr);  // BLE_ADDR_ANY
        key.idx = 0;
        int rc = ble_store_read_peer_sec(&key, &val);
        if (rc != 0 || !val.irk_present) {
            CW_LOG("[KEY] no IRK (rc=%d present=%d)\n", rc, rc ? 0 : val.irk_present);
        } else {
            // SMP keys are little-endian; pick the byte order that resolves the address the
            // phone connected with.
            uint8_t rpa[6], be[16];
            to_display(s_ota_le, rpa, 6);
            to_display(val.irk, be, 16);
            // Only a key that resolves that address is kept: a wrong one would lock for good.
            bool ok = true;
            if (cw::rpa_matches(be, rpa)) memcpy(s_new_irk, be, 16);
            else if (cw::rpa_matches(val.irk, rpa)) memcpy(s_new_irk, val.irk, 16);
            else ok = false;
            CW_LOG("[KEY] IRK %s\n", ok ? "received (verified)" : "does not match the phone, discarded");
            if (ok) s_got_irk = true;
            else { enroll_end(ENROLL_FAILED); return; }
        }
    }
    if (s_got_irk) {
        Preferences p;
        bool ok = p.begin("cw-key", false) && p.putBytes("irk", s_new_irk, 16) == 16;
        p.end();
        if (ok) { memcpy(s_irk, s_new_irk, 16); s_paired = true; }
        enroll_end(ok ? ENROLL_DONE : ENROLL_FAILED);
    } else if ((int32_t)(millis() - s_enroll_until) >= 0) {
        enroll_end(ENROLL_FAILED);
    }
}

KeyEnroll ble_key_enroll_state() { return s_enroll; }
bool ble_key_paired() { return s_paired; }

void ble_key_forget() {
    s_paired = false;
    NimBLEDevice::getScan()->stop();
    NimBLEDevice::deleteAllBonds();
    Preferences p;
    if (p.begin("cw-key", false)) { p.clear(); p.end(); }
    memset(s_irk, 0, sizeof s_irk);
    s_last_ms = 0;
    s_enroll = ENROLL_IDLE;
    if (s_q) xQueueReset(s_q);
    CW_LOG("[KEY] forgotten\n");
}

bool ble_key_pop(KeySighting &out) {
    if (!s_q || xQueueReceive(s_q, &out, 0) != pdTRUE) return false;
    if (s_log) CW_LOG("[KEY] rssi=%d t=%lu\n", out.rssi, (unsigned long)out.ms);
    return true;
}

bool ble_key_last(int8_t &rssi, uint32_t &age_ms) {
    if (!s_last_ms) return false;
    rssi = s_last_rssi;
    age_ms = millis() - s_last_ms;
    return true;
}

void ble_key_set_battery(bool on_battery) {
    if (on_battery == s_battery) return;
    s_battery = on_battery;
    if (s_enroll != ENROLL_WAITING) scan_start();
}

void ble_key_set_log(bool on) { s_log = on; }

void ble_key_counters(uint32_t &adv, uint32_t &rpa, bool &scanning) {
    adv = s_adv_seen;
    rpa = s_rpa_seen;
    scanning = NimBLEDevice::getScan()->isScanning();
}
