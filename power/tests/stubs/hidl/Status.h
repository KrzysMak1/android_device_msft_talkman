#pragma once
namespace android {
namespace hardware {
template <typename T>
struct Return {
    Return(T v) : value(v) {}
    T value;
};
struct Void {};
template <>
struct Return<void> {
    Return() {}
    Return(Void) {}
};
}  // namespace hardware
}  // namespace android
