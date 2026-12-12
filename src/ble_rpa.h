#pragma once
// Resolvable private address (RPA) matching for the Bluetooth proximity lock.
// Phones rotate their BLE address; with the phone's identity resolving key (IRK)
// we can tell whether an address belongs to it. Pure code, host-tested (test/test_rpa).
//
// Byte order: everything here is big-endian / display order, as the Bluetooth spec
// prints it (IRK "ec02...9b" -> irk[0]=0xec; address aa:bb:cc:dd:ee:ff -> addr[0]=0xaa).
// NimBLE stores keys and addresses little-endian: reverse them before calling.
#include <stdint.h>

namespace cw {

// AES-128 encrypt one block (FIPS-197), the spec's security function e().
void aes128_encrypt(const uint8_t key[16], const uint8_t in[16], uint8_t out[16]);

// True when addr is a resolvable private address (top bits 01) generated from irk:
// ah(irk, prand) == hash, with prand = addr[0..2] and hash = addr[3..5].
bool rpa_matches(const uint8_t irk[16], const uint8_t addr[6]);

}  // namespace cw
