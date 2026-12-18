#include <unity.h>
#include "../../src/price_signal.h"

using namespace cw;

void setUp() {}
void tearDown() {}

static void test_classify() {
    TEST_ASSERT_EQUAL(MOVE_NONE, classify_move(0, 100, 0.5));      // first round after boot
    TEST_ASSERT_EQUAL(MOVE_NONE, classify_move(100, 0, 0.5));
    TEST_ASSERT_EQUAL(MOVE_NONE, classify_move(100, 100, 0.5));
    TEST_ASSERT_EQUAL(MOVE_UP, classify_move(100, 100.01, 0.5));
    TEST_ASSERT_EQUAL(MOVE_DOWN, classify_move(100, 99.6, 0.5));
    TEST_ASSERT_EQUAL(MOVE_BIG_DOWN, classify_move(100, 99.5, 0.5));  // exactly at threshold
    TEST_ASSERT_EQUAL(MOVE_BIG_DOWN, classify_move(100, 97, 0.5));
}

static void test_drop_from_peak() {
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, -5.0, drop_from_peak_pct(100, 95));
    TEST_ASSERT_EQUAL_DOUBLE(0.0, drop_from_peak_pct(0, 95));     // no reference: no alert
    TEST_ASSERT_EQUAL_DOUBLE(0.0, drop_from_peak_pct(100, 0));
    TEST_ASSERT_EQUAL_DOUBLE(0.0, drop_from_peak_pct(100, 101));  // above peak: clamp
}

static void test_rise_from_low() {
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 5.0, rise_from_low_pct(100, 105));
    TEST_ASSERT_EQUAL_DOUBLE(0.0, rise_from_low_pct(0, 105));    // no reference: no alert
    TEST_ASSERT_EQUAL_DOUBLE(0.0, rise_from_low_pct(100, 0));
    TEST_ASSERT_EQUAL_DOUBLE(0.0, rise_from_low_pct(100, 99));   // below the low: clamp
    // Levels work like the drop's, on the negated rise: +5% -> 1, +10.2% -> 2, back under +4% -> re-arm.
    TEST_ASSERT_EQUAL(1, next_alert_level(0, -rise_from_low_pct(100, 105), 5));
    TEST_ASSERT_EQUAL(2, next_alert_level(1, -rise_from_low_pct(100, 110.2), 5));
    TEST_ASSERT_EQUAL(0, next_alert_level(2, -rise_from_low_pct(100, 103.9), 5));
}

static void test_alert_level() {
    TEST_ASSERT_EQUAL(0, next_alert_level(0, -3.9, 5));
    TEST_ASSERT_EQUAL(1, next_alert_level(0, -5.0, 5));
    TEST_ASSERT_EQUAL(1, next_alert_level(1, -5.3, 5));   // same level: caller must not refire
    TEST_ASSERT_EQUAL(2, next_alert_level(1, -10.2, 5));
    TEST_ASSERT_EQUAL(2, next_alert_level(2, -4.5, 5));   // still below -(N-1)%: stays
    TEST_ASSERT_EQUAL(0, next_alert_level(2, -3.9, 5));   // recovered: re-arm
}

static void test_flash_due() {
    // The flash compares against the price of ~1 minute ago, whatever the refresh rate.
    TEST_ASSERT_FALSE(cw::flash_due(1000, 1000 + 10300));   // one fast round later
    TEST_ASSERT_FALSE(cw::flash_due(1000, 1000 + 51500));   // five rounds
    TEST_ASSERT_TRUE(cw::flash_due(1000, 1000 + 61800));    // six rounds of ~10.3 s
    TEST_ASSERT_TRUE(cw::flash_due(1000, 1000 + 59900));    // 60 s cadence with a little jitter
    TEST_ASSERT_TRUE(cw::flash_due(1000, 1000 + 300000));   // battery: every round
    TEST_ASSERT_TRUE(cw::flash_due(0xFFFFF000u, 0xFFFFF000u + 60000));  // millis() wrap
}

static void test_window_size() {
    char b[8];
    fmt_window_size(6, b, sizeof b);
    TEST_ASSERT_EQUAL_STRING("6h", b);
    fmt_window_size(1, b, sizeof b);
    TEST_ASSERT_EQUAL_STRING("1h", b);
    fmt_window_size(24, b, sizeof b);
    TEST_ASSERT_EQUAL_STRING("1d", b);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_classify);
    RUN_TEST(test_drop_from_peak);
    RUN_TEST(test_rise_from_low);
    RUN_TEST(test_alert_level);
    RUN_TEST(test_window_size);
    RUN_TEST(test_flash_due);
    return UNITY_END();
}
