#include <unity.h>
#include <stdio.h>
#include <string.h>

#include "ble_rpa.h"

void setUp() {}
void tearDown() {}

static void hex(const char *s, uint8_t *out, int n) {
    for (int i = 0; i < n; ++i) { unsigned v; sscanf(s + 2 * i, "%2x", &v); out[i] = (uint8_t)v; }
}

static void test_aes_fips197() {
    uint8_t key[16], in[16], want[16], out[16];
    hex("000102030405060708090a0b0c0d0e0f", key, 16);
    hex("00112233445566778899aabbccddeeff", in, 16);
    hex("69c4e0d86a7b0430d8cdb78070b4c55a", want, 16);
    cw::aes128_encrypt(key, in, out);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, out, 16);
}

static void test_rpa() {
    // Bluetooth Core spec Vol 3 Part H, D.7 (ah random address hash).
    uint8_t irk[16];
    hex("ec0234a357c8ad05341010a60a397d9b", irk, 16);
    uint8_t addr[6] = {0x70, 0x81, 0x94, 0x0d, 0xfb, 0xaa};
    TEST_ASSERT_TRUE(cw::rpa_matches(irk, addr));
    uint8_t bad[6];
    memcpy(bad, addr, 6); bad[5] ^= 0x01;
    TEST_ASSERT_FALSE(cw::rpa_matches(irk, bad));
    uint8_t stat[6] = {0xC0, 0x81, 0x94, 0x0d, 0xfb, 0xaa};  // static random: not an RPA
    TEST_ASSERT_FALSE(cw::rpa_matches(irk, stat));
    uint8_t other[16];
    memcpy(other, irk, 16); other[0] ^= 0xFF;
    TEST_ASSERT_FALSE(cw::rpa_matches(other, addr));
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_aes_fips197);
    RUN_TEST(test_rpa);
    return UNITY_END();
}
