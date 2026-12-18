#include <unity.h>
#include <string.h>
#include "../../src/config_model.h"

void setUp() {}
void tearDown() {}

static void test_defaults() {
    CwConfig c; config_defaults(c);
    TEST_ASSERT_EQUAL(5, c.balance_interval_min);
    TEST_ASSERT_FALSE(config_has_wifi(c));
    TEST_ASSERT_EQUAL(0, config_total_wallets(c));
    TEST_ASSERT_TRUE(c.tls_verify);
}

static void test_apply_roundtrip() {
    CwConfig c; config_defaults(c);
    JsonDocument in;
    deserializeJson(in, R"({"wifi":{"ssid":"casa","password":"secreto"},
      "wallets":{"btc":[{"address":"bc1qxy2kgdygjrsqtzq2n0yrf2493p83kkfjhx0wlh","label":"Ledger"}],
                 "eth":["0xde0B295669a9FD93d5F28D9Ec85E40f4cb697BAe"],
                 "sol":[]},
      "balance_interval_min":10,"endpoints":{"eth":"https://cloudflare-eth.com/"}})");
    char err[64] = "";
    TEST_ASSERT_TRUE_MESSAGE(config_apply_json(c, in.as<JsonVariantConst>(), err, sizeof err), err);
    TEST_ASSERT_EQUAL_STRING("casa", c.wifi_ssid);
    TEST_ASSERT_EQUAL(1, c.wallet_count[cw::BTC]);
    TEST_ASSERT_EQUAL_STRING("Ledger", c.wallets[cw::BTC][0].label);
    TEST_ASSERT_EQUAL(1, c.wallet_count[cw::ETH]);
    TEST_ASSERT_EQUAL(0, c.wallet_count[cw::SOL]);
    TEST_ASSERT_EQUAL(10, c.balance_interval_min);
    TEST_ASSERT_EQUAL_STRING("https://cloudflare-eth.com", c.eth_rpc);

    JsonDocument out;
    config_to_json(c, out.to<JsonObject>(), false);
    TEST_ASSERT_TRUE(out["wifi"]["password"].isNull());
    TEST_ASSERT_TRUE(out["wifi"]["has_password"].as<bool>());
    TEST_ASSERT_EQUAL_STRING("Ledger", out["wallets"]["btc"][0]["label"]);

    // partial update keeps the password and other wallets
    JsonDocument in2;
    deserializeJson(in2, R"({"wifi":{"ssid":"oficina"}})");
    TEST_ASSERT_TRUE(config_apply_json(c, in2.as<JsonVariantConst>(), err, sizeof err));
    TEST_ASSERT_EQUAL_STRING("secreto", c.wifi_pass);
    TEST_ASSERT_EQUAL(1, c.wallet_count[cw::ETH]);
}

static void test_invalid_is_atomic() {
    CwConfig c; config_defaults(c);
    JsonDocument in;
    deserializeJson(in, R"({"wifi":{"ssid":"x"},"wallets":{"eth":["0x123"]}})");
    char err[64] = "";
    TEST_ASSERT_FALSE(config_apply_json(c, in.as<JsonVariantConst>(), err, sizeof err));
    TEST_ASSERT_NOT_NULL(strstr(err, "ETH"));
    TEST_ASSERT_EQUAL_STRING("", c.wifi_ssid);  // untouched

    JsonDocument in2;
    deserializeJson(in2, R"({"balance_interval_min":0})");
    TEST_ASSERT_FALSE(config_apply_json(c, in2.as<JsonVariantConst>(), err, sizeof err));
    JsonDocument in3;
    deserializeJson(in3, R"({"endpoints":{"sol":"http://insecure"}})");
    TEST_ASSERT_FALSE(config_apply_json(c, in3.as<JsonVariantConst>(), err, sizeof err));
}

static void test_font_size() {
    CwConfig c; config_defaults(c);
    TEST_ASSERT_EQUAL(1, c.font_size);
    char err[96];
    JsonDocument in;
    deserializeJson(in, R"({"font_size":2})");
    TEST_ASSERT_TRUE(config_apply_json(c, in.as<JsonVariantConst>(), err, sizeof err));
    TEST_ASSERT_EQUAL(2, c.font_size);
    JsonDocument out;
    config_to_json(c, out.to<JsonObject>(), false);
    TEST_ASSERT_EQUAL(2, out["font_size"].as<int>());
    deserializeJson(in, R"({"font_size":3})");
    TEST_ASSERT_FALSE(config_apply_json(c, in.as<JsonVariantConst>(), err, sizeof err));
    TEST_ASSERT_EQUAL(2, c.font_size);  // rejected change leaves config untouched
}

static void test_sol_rpc_migration() {
    CwConfig c; config_defaults(c);
    TEST_ASSERT_EQUAL_STRING(CW_DEFAULT_SOL_RPC, c.sol_rpc);
    char err[96];
    JsonDocument in;
    deserializeJson(in, R"({"endpoints":{"sol":"https://api.mainnet-beta.solana.com/"}})");
    TEST_ASSERT_TRUE(config_apply_json(c, in.as<JsonVariantConst>(), err, sizeof err));
    TEST_ASSERT_EQUAL_STRING(CW_DEFAULT_SOL_RPC, c.sol_rpc);
    deserializeJson(in, R"({"endpoints":{"sol":"https://my.rpc.example"}})");
    TEST_ASSERT_TRUE(config_apply_json(c, in.as<JsonVariantConst>(), err, sizeof err));
    TEST_ASSERT_EQUAL_STRING("https://my.rpc.example", c.sol_rpc);  // custom endpoints untouched
}

static void test_alert_drop() {
    CwConfig c; config_defaults(c);
    TEST_ASSERT_EQUAL(5, c.alert_drop_pct);
    char err[96];
    JsonDocument in;
    deserializeJson(in, R"({"alert_drop_pct":0})");
    TEST_ASSERT_TRUE(config_apply_json(c, in.as<JsonVariantConst>(), err, sizeof err));
    TEST_ASSERT_EQUAL(0, c.alert_drop_pct);
    deserializeJson(in, R"({"alert_drop_pct":80})");
    TEST_ASSERT_FALSE(config_apply_json(c, in.as<JsonVariantConst>(), err, sizeof err));
}

static void test_alert_rise() {
    CwConfig c; config_defaults(c);
    TEST_ASSERT_EQUAL(5, c.alert_rise_pct);
    char err[96];
    JsonDocument in;
    deserializeJson(in, R"({"alert_rise_pct":10})");
    TEST_ASSERT_TRUE(config_apply_json(c, in.as<JsonVariantConst>(), err, sizeof err));
    TEST_ASSERT_EQUAL(10, c.alert_rise_pct);
    deserializeJson(in, R"({"alert_rise_pct":0})");
    TEST_ASSERT_TRUE(config_apply_json(c, in.as<JsonVariantConst>(), err, sizeof err));
    TEST_ASSERT_EQUAL(0, c.alert_rise_pct);
    deserializeJson(in, R"({"alert_rise_pct":51})");
    TEST_ASSERT_FALSE(config_apply_json(c, in.as<JsonVariantConst>(), err, sizeof err));
    TEST_ASSERT_EQUAL_STRING("alert_rise_pct must be 0..50", err);
    JsonDocument out;
    config_to_json(c, out.to<JsonObject>(), false);
    TEST_ASSERT_EQUAL(0, out["alert_rise_pct"].as<int>());
}

static void test_currency2() {
    CwConfig c; config_defaults(c);
    TEST_ASSERT_EQUAL(cw::EUR, c.currency2);
    char err[96];
    JsonDocument in;
    deserializeJson(in, R"({"currency2":"USD"})");
    TEST_ASSERT_TRUE(config_apply_json(c, in.as<JsonVariantConst>(), err, sizeof err));
    TEST_ASSERT_EQUAL(cw::USD, c.currency2);
    deserializeJson(in, R"({"currency2":""})");
    TEST_ASSERT_TRUE(config_apply_json(c, in.as<JsonVariantConst>(), err, sizeof err));
    TEST_ASSERT_EQUAL(CW_CURRENCY2_OFF, c.currency2);
    JsonDocument out;
    config_to_json(c, out.to<JsonObject>(), false);
    TEST_ASSERT_EQUAL_STRING("", out["currency2"].as<const char *>());
    deserializeJson(in, R"({"currency2":"XXX"})");
    TEST_ASSERT_FALSE(config_apply_json(c, in.as<JsonVariantConst>(), err, sizeof err));
    TEST_ASSERT_EQUAL(CW_CURRENCY2_OFF, c.currency2);
}

static void test_alert_settings_changed() {
    CwConfig a; config_defaults(a);
    CwConfig b = a;
    b.brightness = 50; b.currency2 = cw::USD; b.flash_enabled = false;  // unrelated to the drop alert
    TEST_ASSERT_FALSE(config_alert_changed(a, b));
    b.alert_window_h = 12;
    TEST_ASSERT_TRUE(config_alert_changed(a, b));
    b = a; b.alert_drop_pct = 10;
    TEST_ASSERT_TRUE(config_alert_changed(a, b));
    b = a; b.alert_rise_pct = 10;
    TEST_ASSERT_TRUE(config_alert_changed(a, b));
}

static void test_alert_window() {
    CwConfig c; config_defaults(c);
    TEST_ASSERT_EQUAL(6, c.alert_window_h);
    char err[96];
    JsonDocument in;
    deserializeJson(in, R"({"alert_window_h":12})");
    TEST_ASSERT_TRUE(config_apply_json(c, in.as<JsonVariantConst>(), err, sizeof err));
    TEST_ASSERT_EQUAL(12, c.alert_window_h);
    deserializeJson(in, R"({"alert_window_h":5})");  // not in {1,2,4,6,12,24}
    TEST_ASSERT_FALSE(config_apply_json(c, in.as<JsonVariantConst>(), err, sizeof err));
    TEST_ASSERT_EQUAL(12, c.alert_window_h);
    JsonDocument out;
    config_to_json(c, out.to<JsonObject>(), false);
    TEST_ASSERT_EQUAL(12, out["alert_window_h"].as<int>());
}

static void test_flash() {
    CwConfig c; config_defaults(c);
    TEST_ASSERT_TRUE(c.flash_enabled);
    TEST_ASSERT_FLOAT_WITHIN(1e-6, 0.5f, c.flash_red_pct);
    char err[96];
    JsonDocument in;
    deserializeJson(in, R"({"flash_enabled":false,"flash_red_pct":1})");
    TEST_ASSERT_TRUE(config_apply_json(c, in.as<JsonVariantConst>(), err, sizeof err));
    TEST_ASSERT_FALSE(c.flash_enabled);
    TEST_ASSERT_FLOAT_WITHIN(1e-6, 1.0f, c.flash_red_pct);
    deserializeJson(in, R"({"flash_red_pct":0.05})");
    TEST_ASSERT_FALSE(config_apply_json(c, in.as<JsonVariantConst>(), err, sizeof err));
    deserializeJson(in, R"({"flash_red_pct":11})");
    TEST_ASSERT_FALSE(config_apply_json(c, in.as<JsonVariantConst>(), err, sizeof err));
    deserializeJson(in, R"({"flash_enabled":1})");
    TEST_ASSERT_FALSE(config_apply_json(c, in.as<JsonVariantConst>(), err, sizeof err));
    TEST_ASSERT_FLOAT_WITHIN(1e-6, 1.0f, c.flash_red_pct);
    TEST_ASSERT_FALSE(c.flash_enabled);
    JsonDocument out;
    config_to_json(c, out.to<JsonObject>(), false);
    TEST_ASSERT_FALSE(out["flash_enabled"].as<bool>());
    TEST_ASSERT_FLOAT_WITHIN(1e-6, 1.0f, out["flash_red_pct"].as<float>());
}

static void test_refresh_intervals() {
    CwConfig c; config_defaults(c);
    TEST_ASSERT_EQUAL(10, c.price_interval_s);
    TEST_ASSERT_EQUAL(5, c.battery_interval_min);
    // On USB: prices every price_interval_s, balances every balance_interval_min.
    TEST_ASSERT_EQUAL_UINT32(10000, config_price_every_ms(c, false));
    TEST_ASSERT_EQUAL_UINT32(300000, config_balance_every_ms(c, false));
    // On battery: everything every battery_interval_min (balances never more often than on USB).
    TEST_ASSERT_EQUAL_UINT32(300000, config_price_every_ms(c, true));
    TEST_ASSERT_EQUAL_UINT32(300000, config_balance_every_ms(c, true));
    char err[96];
    JsonDocument in;
    deserializeJson(in, R"({"price_interval_s":30,"battery_interval_min":2,"balance_interval_min":10})");
    TEST_ASSERT_TRUE(config_apply_json(c, in.as<JsonVariantConst>(), err, sizeof err));
    TEST_ASSERT_EQUAL_UINT32(30000, config_price_every_ms(c, false));
    TEST_ASSERT_EQUAL_UINT32(120000, config_price_every_ms(c, true));
    TEST_ASSERT_EQUAL_UINT32(600000, config_balance_every_ms(c, true));
    deserializeJson(in, R"({"price_interval_s":9})");
    TEST_ASSERT_FALSE(config_apply_json(c, in.as<JsonVariantConst>(), err, sizeof err));
    deserializeJson(in, R"({"price_interval_s":601})");
    TEST_ASSERT_FALSE(config_apply_json(c, in.as<JsonVariantConst>(), err, sizeof err));
    deserializeJson(in, R"({"battery_interval_min":0})");
    TEST_ASSERT_FALSE(config_apply_json(c, in.as<JsonVariantConst>(), err, sizeof err));
    deserializeJson(in, R"({"battery_interval_min":61})");
    TEST_ASSERT_FALSE(config_apply_json(c, in.as<JsonVariantConst>(), err, sizeof err));
    TEST_ASSERT_EQUAL(30, c.price_interval_s);
    TEST_ASSERT_EQUAL(2, c.battery_interval_min);
    JsonDocument out;
    config_to_json(c, out.to<JsonObject>(), false);
    TEST_ASSERT_EQUAL(30, out["price_interval_s"].as<int>());
    TEST_ASSERT_EQUAL(2, out["battery_interval_min"].as<int>());
}

static void test_battery_screen() {
    CwConfig c; config_defaults(c);
    TEST_ASSERT_EQUAL(15, c.battery_screen_s);  // on battery the screen sleeps 15 s after the last touch
    char err[96];
    JsonDocument in;
    deserializeJson(in, R"({"battery_screen_s":60})");
    TEST_ASSERT_TRUE(config_apply_json(c, in.as<JsonVariantConst>(), err, sizeof err));
    TEST_ASSERT_EQUAL(60, c.battery_screen_s);
    deserializeJson(in, R"({"battery_screen_s":0})");  // 0 = always on
    TEST_ASSERT_TRUE(config_apply_json(c, in.as<JsonVariantConst>(), err, sizeof err));
    TEST_ASSERT_EQUAL(0, c.battery_screen_s);
    deserializeJson(in, R"({"battery_screen_s":4})");
    TEST_ASSERT_FALSE(config_apply_json(c, in.as<JsonVariantConst>(), err, sizeof err));
    TEST_ASSERT_EQUAL_STRING("battery_screen_s must be 0 or 5..600", err);
    deserializeJson(in, R"({"battery_screen_s":601})");
    TEST_ASSERT_FALSE(config_apply_json(c, in.as<JsonVariantConst>(), err, sizeof err));
    TEST_ASSERT_EQUAL(0, c.battery_screen_s);
    JsonDocument out;
    config_to_json(c, out.to<JsonObject>(), false);
    TEST_ASSERT_EQUAL(0, out["battery_screen_s"].as<int>());
    // When the screen goes off: only on battery, after the timeout, never with 0.
    TEST_ASSERT_FALSE(config_screen_off(c, true, 3600000));  // 0 = always on
    c.battery_screen_s = 15;
    TEST_ASSERT_FALSE(config_screen_off(c, false, 3600000));  // USB: always on
    TEST_ASSERT_FALSE(config_screen_off(c, true, 14999));
    TEST_ASSERT_TRUE(config_screen_off(c, true, 15000));
}

static void test_lock_settings() {
    CwConfig c; config_defaults(c);
    TEST_ASSERT_FALSE(c.lock_enabled);
    TEST_ASSERT_EQUAL(-85, c.lock_rssi);
    TEST_ASSERT_TRUE(c.lock_show_prices);
    char err[96];
    JsonDocument in;
    deserializeJson(in, R"({"lock_enabled":true,"lock_rssi":-75,"lock_show_prices":false})");
    TEST_ASSERT_TRUE(config_apply_json(c, in.as<JsonVariantConst>(), err, sizeof err));
    JsonDocument out;
    config_to_json(c, out.to<JsonObject>(), false);
    TEST_ASSERT_TRUE(out["lock_enabled"].as<bool>());
    TEST_ASSERT_EQUAL(-75, out["lock_rssi"].as<int>());
    TEST_ASSERT_FALSE(out["lock_show_prices"].as<bool>());
    const char *bad[] = {R"({"lock_rssi":-59})", R"({"lock_rssi":-101})", R"({"lock_rssi":"x"})",
                         R"({"lock_enabled":1})", R"({"lock_show_prices":"yes"})"};
    for (const char *b : bad) {
        deserializeJson(in, b);
        TEST_ASSERT_FALSE(config_apply_json(c, in.as<JsonVariantConst>(), err, sizeof err));
    }
    TEST_ASSERT_TRUE(c.lock_enabled);
    TEST_ASSERT_EQUAL(-75, c.lock_rssi);
    TEST_ASSERT_FALSE(c.lock_show_prices);
}

static void test_currency() {
    CwConfig c; config_defaults(c);
    TEST_ASSERT_EQUAL(cw::USD, c.currency);
    char err[96];
    JsonDocument in, out;
    deserializeJson(in, R"({"currency":"EUR"})");
    TEST_ASSERT_TRUE(config_apply_json(c, in.as<JsonVariantConst>(), err, sizeof err));
    config_to_json(c, out.to<JsonObject>(), false);
    TEST_ASSERT_EQUAL_STRING("EUR", out["currency"]);
    deserializeJson(in, R"({"currency":"XYZ"})");
    TEST_ASSERT_FALSE(config_apply_json(c, in.as<JsonVariantConst>(), err, sizeof err));
    TEST_ASSERT_EQUAL(cw::EUR, c.currency);
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_defaults);
    RUN_TEST(test_apply_roundtrip);
    RUN_TEST(test_invalid_is_atomic);
    RUN_TEST(test_font_size);
    RUN_TEST(test_currency);
    RUN_TEST(test_alert_drop);
    RUN_TEST(test_alert_rise);
    RUN_TEST(test_alert_window);
    RUN_TEST(test_currency2);
    RUN_TEST(test_alert_settings_changed);
    RUN_TEST(test_flash);
    RUN_TEST(test_refresh_intervals);
    RUN_TEST(test_battery_screen);
    RUN_TEST(test_lock_settings);
    RUN_TEST(test_sol_rpc_migration);
    return UNITY_END();
}
