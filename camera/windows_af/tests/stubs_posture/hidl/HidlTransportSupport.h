#pragma once

#include <cstdint>

namespace android {
using status_t = int32_t;
namespace hardware {
int setupTransportPolling();
status_t handleTransportPoll(int fd);
}  // namespace hardware
}  // namespace android
