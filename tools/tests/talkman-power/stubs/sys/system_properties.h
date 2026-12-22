#pragma once
#include <stdint.h>
struct prop_info;
struct timespec;
const prop_info* __system_property_find(const char* name);
uint32_t __system_property_serial(const prop_info* info);
bool __system_property_wait(const prop_info*, uint32_t, uint32_t*, const struct timespec*);
