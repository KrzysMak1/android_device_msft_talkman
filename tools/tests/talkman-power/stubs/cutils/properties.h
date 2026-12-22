#pragma once
#include <stdint.h>
#define PROPERTY_VALUE_MAX 92
int property_get(const char* key, char* value, const char* fallback);
int property_set(const char* key, const char* value);
int32_t property_get_int32(const char* key, int32_t fallback);
