#pragma once
#include "config_model.h"
// NVS persistence of CwConfig (stored as one JSON blob, secrets included).
void storage_load(CwConfig &c);
bool storage_save(const CwConfig &c);
void storage_erase();
// Chart ranges last picked on the dashboard and the detail view (ChartRange; default 24H).
void storage_load_ranges(uint8_t &dash, uint8_t &detail);
void storage_save_ranges(uint8_t dash, uint8_t detail);
