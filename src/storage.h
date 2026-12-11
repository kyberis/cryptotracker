#pragma once
#include "config_model.h"
// NVS persistence of CwConfig (stored as one JSON blob, secrets included).
void storage_load(CwConfig &c);
bool storage_save(const CwConfig &c);
void storage_erase();
