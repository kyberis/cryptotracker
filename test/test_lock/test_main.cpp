#include <unity.h>

#include "lock_model.h"

using cw::ProximityLock;

void setUp() {}
void tearDown() {}

static const cw::LockParams USB = cw::lock_params(-85, false);
static const cw::LockParams BATT = cw::lock_params(-85, true);

// Unlocked with two strong sightings at base+1000 and base+2000 (last good = base+2000).
static void unlock_at(ProximityLock &l, uint32_t base) {
    l.reset(base);
    l.sighting(base + 1000, -60);
    l.sighting(base + 2000, -60);
    TEST_ASSERT_FALSE(l.update(base + 2000, USB));
}

static void test_params() {
    TEST_ASSERT_EQUAL(-85, USB.threshold);
    TEST_ASSERT_EQUAL(4, USB.hysteresis_db);
    TEST_ASSERT_EQUAL_UINT32(30000, USB.lock_after_ms);
    TEST_ASSERT_EQUAL_UINT32(60000, BATT.lock_after_ms);
    TEST_ASSERT_EQUAL_UINT32(5000, USB.unlock_window_ms);
}

static void test_starts_locked() {
    ProximityLock l;
    l.reset(0);
    TEST_ASSERT_TRUE(l.update(1000, USB));
    TEST_ASSERT_FALSE(l.seen());
}

static void test_unlock_needs_two() {
    ProximityLock l;
    l.reset(0);
    l.sighting(1000, -60);
    TEST_ASSERT_TRUE(l.update(1000, USB));
    l.sighting(2000, -60);
    TEST_ASSERT_FALSE(l.update(2000, USB));
    TEST_ASSERT_TRUE(l.seen());
    TEST_ASSERT_EQUAL(-60, l.avg_rssi());
}

static void test_single_spike_no_unlock() {
    ProximityLock l;
    l.reset(0);
    l.sighting(1000, -50);
    TEST_ASSERT_TRUE(l.update(1000, USB));
    l.sighting(7000, -50);  // second one 6 s later: outside the 5 s window
    TEST_ASSERT_TRUE(l.update(7000, USB));
    l.sighting(8000, -50);
    TEST_ASSERT_FALSE(l.update(8000, USB));
}

static void weak_reading_no_lock(uint32_t base) {
    ProximityLock l;
    unlock_at(l, base);
    l.sighting(base + 3000, -95);  // EMA -70.5: still good
    TEST_ASSERT_FALSE(l.update(base + 3000, USB));
    TEST_ASSERT_FALSE(l.update(base + 3000 + 29999, USB));
    TEST_ASSERT_TRUE(l.update(base + 3000 + 30000, USB));
}

static void test_weak_reading_no_lock() { weak_reading_no_lock(0); }
static void test_lock_wrap() { weak_reading_no_lock(0xFFFFF000u); }

static void test_hysteresis() {
    ProximityLock locked;
    locked.reset(0);
    for (uint32_t t = 1000; t <= 10000; t += 1000) locked.sighting(t, -83);  // >= -85 but < -81
    TEST_ASSERT_TRUE(locked.update(10000, USB));

    ProximityLock open;
    unlock_at(open, 0);
    for (uint32_t t = 3000; t <= 40000; t += 1000) open.sighting(t, -83);
    TEST_ASSERT_FALSE(open.update(40000, USB));
}

static void test_battery_slower() {
    ProximityLock l;
    unlock_at(l, 0);
    TEST_ASSERT_FALSE(l.update(32000, BATT));
    TEST_ASSERT_TRUE(l.update(62000, BATT));
}

static void test_weak_trend_locks() {
    ProximityLock l;
    unlock_at(l, 0);
    for (uint32_t t = 3000; t <= 60000; t += 1000) l.sighting(t, -95);  // seen, but far
    TEST_ASSERT_TRUE(l.update(60000, USB));
}

static void test_sighting_after_now() {
    // A sighting stamped a few ms after the loop read millis() must not look 49 days old.
    ProximityLock l;
    l.reset(0);
    l.sighting(1005, -60);
    l.sighting(2005, -60);
    TEST_ASSERT_FALSE(l.update(2000, USB));
    l.sighting(3005, -60);
    TEST_ASSERT_FALSE(l.update(3000, USB));
}

static void test_relock_forgets_average() {
    // Desk-strength average before leaving must not help a faint far-away pair unlock.
    ProximityLock l;
    l.reset(0);
    l.sighting(1000, -40);
    l.sighting(2000, -40);
    TEST_ASSERT_FALSE(l.update(2000, USB));
    TEST_ASSERT_TRUE(l.update(32000, USB));
    l.sighting(40000, -92);
    l.sighting(41000, -92);
    TEST_ASSERT_TRUE(l.update(41000, USB));
}

static void test_gap_restarts_average() {
    // A faint sighting after a long silence must not extend the unlock.
    ProximityLock l;
    unlock_at(l, 0);
    l.sighting(20000, -95);
    TEST_ASSERT_TRUE(l.update(32000, USB));
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_params);
    RUN_TEST(test_starts_locked);
    RUN_TEST(test_unlock_needs_two);
    RUN_TEST(test_single_spike_no_unlock);
    RUN_TEST(test_weak_reading_no_lock);
    RUN_TEST(test_lock_wrap);
    RUN_TEST(test_hysteresis);
    RUN_TEST(test_battery_slower);
    RUN_TEST(test_weak_trend_locks);
    RUN_TEST(test_sighting_after_now);
    RUN_TEST(test_relock_forgets_average);
    RUN_TEST(test_gap_restarts_average);
    return UNITY_END();
}
