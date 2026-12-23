#pragma once
#include <string>
namespace android {
namespace base {
std::string GetProperty(const std::string &key, const std::string &default_value);
}
}  // namespace android
